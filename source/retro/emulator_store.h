#pragma once
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "webman/webman_types.h"

namespace retro {

// One emulator of assets/emulators.json.
struct EmulatorPackage {
    std::string file;  // name in USRDIR/cores
    std::string name;
    std::vector<std::string> systems;
    uint64_t size = 0;
    std::string sha256;
};

struct EmulatorManifest {
    std::string base_url;  // a folder on the web or a webMAN path such as /net0/EMULATORS; empty: not published
    std::vector<EmulatorPackage> packages;
};

bool parse_manifest(const std::string& json, EmulatorManifest& out);

struct InstallStatus {
    bool running = false;
    std::string current;
    size_t done = 0, total = 0;
    int percent = 0;
    std::string error;
};

// Installs the emulators the ROM library needs into ZLuncher's own USRDIR/cores.
class EmulatorStore {
public:
    bool load(const std::string& assets_root, const std::string& cores_dir);
    const EmulatorManifest& manifest() const { return manifest_; }

    const EmulatorPackage* package_for(const std::string& system) const;
    bool installed(const EmulatorPackage& package) const;
    // Packages for these systems that are missing or differ from the manifest. Each file is listed once.
    std::vector<EmulatorPackage> missing(const std::vector<std::string>& systems) const;

    std::string source(const webman::WebmanConfig& cfg) const;
    bool install_async(const webman::WebmanConfig& cfg, const std::vector<std::string>& systems, std::string& message);
    void cancel() { cancel_ = true; }
    InstallStatus status() const;

private:
    std::string install(const webman::WebmanConfig& cfg, const EmulatorPackage& package);

    EmulatorManifest manifest_;
    std::string cores_dir_;
    mutable std::mutex mu_;
    InstallStatus status_;
    std::atomic<bool> cancel_{false};
};

EmulatorStore& emulator_store();

}  // namespace retro
