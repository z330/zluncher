#include "retro/emulator_store.h"

#include <algorithm>

#include "core/fs.h"
#include "core/json.h"
#include "core/log.h"
#include "core/redraw.h"
#include "core/sha256.h"
#include "core/text.h"
#include "core/worker.h"
#include "net/http.h"
#include "webman/webman_client.h"

namespace retro {
namespace {

bool safe_core_name(const std::string& name) {
    if (name.empty() || name[0] == '.' || name.size() > 64) return false;
    for (unsigned char c : name)
        if (!isalnum(c) && c != '_' && c != '-' && c != '.') return false;
    std::string low = name;
    for (char& c : low) c = (char)tolower((unsigned char)c);
    return lib::ends_with(low, ".self");
}

}  // namespace

bool parse_manifest(const std::string& json, EmulatorManifest& out) {
    bool ok = false;
    const lib::Json root = lib::Json::parse(json, &ok);
    if (!ok || !root.is_object() || !root["emulators"].is_array()) return false;
    EmulatorManifest m;
    m.base_url = root["base_url"].str();
    for (const auto& e : root["emulators"].items()) {
        EmulatorPackage p;
        p.file = e["file"].str();
        p.name = e["name"].str();
        p.size = (uint64_t)e["size"].integer(0);
        p.sha256 = e["sha256"].str();
        for (const auto& s : e["systems"].items()) p.systems.push_back(s.str());
        // A file name goes into a path and the hash is what makes a download trustworthy.
        if (!safe_core_name(p.file) || !p.size || p.sha256.size() != 64 || p.systems.empty()) return false;
        m.packages.push_back(std::move(p));
    }
    out = std::move(m);
    return true;
}

bool EmulatorStore::load(const std::string& assets_root, const std::string& cores_dir) {
    cores_dir_ = cores_dir;
    std::string text;
    const auto path = lib::join_path(assets_root, "emulators.json");
    if (!lib::read_file(path, text, 1024 * 1024) || !parse_manifest(text, manifest_)) {
        LOG("emulators: no usable list at %s", path.c_str());
        return false;
    }
    LOG("emulators: %zu in the list, source %s", manifest_.packages.size(),
        manifest_.base_url.empty() ? "(none)" : manifest_.base_url.c_str());
    return true;
}

const EmulatorPackage* EmulatorStore::package_for(const std::string& system) const {
    for (const auto& p : manifest_.packages)
        if (std::find(p.systems.begin(), p.systems.end(), system) != p.systems.end()) return &p;
    return nullptr;
}

bool EmulatorStore::installed(const EmulatorPackage& package) const {
    const auto path = lib::join_path(cores_dir_, package.file);
    return lib::file_exists(path) && lib::file_size(path) == package.size;
}

std::vector<EmulatorPackage> EmulatorStore::missing(const std::vector<std::string>& systems) const {
    std::vector<EmulatorPackage> out;
    for (const auto& system : systems) {
        const auto* p = package_for(system);
        if (!p || installed(*p)) continue;
        if (std::none_of(out.begin(), out.end(), [&](const EmulatorPackage& o) { return o.file == p->file; })) out.push_back(*p);
    }
    return out;
}

std::string EmulatorStore::source(const webman::WebmanConfig& cfg) const {
    return cfg.emulator_source.empty() ? manifest_.base_url : cfg.emulator_source;
}

InstallStatus EmulatorStore::status() const {
    std::lock_guard<std::mutex> lock(mu_);
    return status_;
}

std::string EmulatorStore::install(const webman::WebmanConfig& cfg, const EmulatorPackage& package) {
    std::string base = source(cfg);
    if (lib::starts_with(base, "/")) base = webman::base_url(cfg) + webman::url_encode(base);
    if (!lib::ends_with(base, "/")) base += "/";
    if (!lib::make_dirs(cores_dir_)) return "Cannot create " + cores_dir_;
    const auto target = lib::join_path(cores_dir_, package.file);
    const auto part = target + ".part";
    lib::remove_file(part);

    lib::HttpRequest req;
    req.url = base + webman::url_encode(package.file);
    req.timeout_seconds = 600;
    req.max_bytes = package.size;
    req.stop = [this] { return cancel_.load(); };
    const auto space = [&](uint64_t, uint64_t, std::string& error) {
        uint64_t available = 0;
        if (lib::free_space(cores_dir_, available) && available > package.size + 64ull * 1024 * 1024) return true;
        error = "Not enough free space on the HDD.";
        return false;
    };
    const auto progress = [&](uint64_t done, uint64_t) {
        std::lock_guard<std::mutex> lock(mu_);
        status_.percent = (int)std::min<uint64_t>(100, done * 100 / package.size);
        lib::request_redraw();
        return !cancel_.load();
    };
    const auto resp = lib::http_download(req, part, progress, false, space);
    std::string error;
    if (cancel_) error = "Cancelled.";
    else if (!resp.ok()) error = lib::describe_failure(resp);
    else if (lib::file_size(part) != package.size || lib::sha256_file(part) != package.sha256)
        error = "The download does not match its checksum.";
    else if ((lib::file_exists(target) && !lib::remove_file(target)) || !lib::rename_file(part, target))
        error = "Cannot write " + target;
    if (!error.empty()) {
        lib::remove_file(part);
        return package.name + ": " + error;
    }
    return "";
}

bool EmulatorStore::install_async(const webman::WebmanConfig& cfg, const std::vector<std::string>& systems,
                                  std::string& message) {
    const auto queue = missing(systems);
    if (queue.empty()) {
        message = "Every emulator your library needs is installed.";
        return false;
    }
    if (source(cfg).empty()) {
        message = "No download source is set for emulators.";
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (status_.running) {
            message = "Already installing emulators.";
            return false;
        }
        status_ = {};
        status_.running = true;
        status_.total = queue.size();
        cancel_ = false;
    }
    message = "Installing " + std::to_string(queue.size()) + (queue.size() == 1 ? " emulator" : " emulators");
    lib::run_async([this, cfg, queue] {
        for (const auto& package : queue) {
            if (cancel_) break;
            {
                std::lock_guard<std::mutex> lock(mu_);
                status_.current = package.name;
                status_.percent = 0;
            }
            lib::request_redraw();
            const auto error = install(cfg, package);
            LOG("emulators: %s %s", package.file.c_str(), error.empty() ? "installed" : error.c_str());
            std::lock_guard<std::mutex> lock(mu_);
            if (error.empty()) ++status_.done;
            else status_.error = error;
        }
        std::lock_guard<std::mutex> lock(mu_);
        status_.running = false;
        lib::request_redraw();
    });
    return true;
}

EmulatorStore& emulator_store() {
    static EmulatorStore store;
    return store;
}

}  // namespace retro
