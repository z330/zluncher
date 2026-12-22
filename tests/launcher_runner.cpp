#include "tests/test.h"
#include "net/http.h"
#include "pal/services.h"
#include "core/fs.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <algorithm>
#include <map>
#include <vector>
#include "core/redraw.h"
#include "core/worker.h"

namespace test {
struct Case { const char* name; Fn fn; };
static std::vector<Case>& cases() { static std::vector<Case> c; return c; }
static int g_failures = 0;
static std::string g_temp;
Register::Register(const char* name, Fn fn) { cases().push_back({name, fn}); }
void fail(const char* file, int line, const char* expr) {
    printf("    FAIL %s:%d: %s\n", file, line, expr);
    ++g_failures;
}
const std::string& temp_dir() { return g_temp; }
bool keys_loaded() { return false; }
// The only "server": URL to body. Everything else is offline.
std::map<std::string, std::string>& web() { static std::map<std::string, std::string> w; return w; }
}

namespace lib {
HttpResponse http_request(const HttpRequest& req) {
    HttpResponse r;
    const auto page = test::web().find(req.url);
    if (page != test::web().end()) {
        r.status = 200;
        r.body = page->second;
        for (const auto& h : req.headers) {
            unsigned long from = 0, to = 0;
            if (h.first == "Range" && sscanf(h.second.c_str(), "bytes=%lu-%lu", &from, &to) == 2) {
                r.status = 206;
                r.body = r.body.substr(std::min<size_t>(from, r.body.size()), to - from + 1);
            }
        }
        return r;
    }
    // A page called DOWN stands for a webMAN that does not answer at all.
    const bool missing = !test::web().empty() && !test::web().count("DOWN");
    r.status = missing ? 404 : -1;
    r.error = missing ? "HTTP 404" : "offline test";
    return r;
}
HttpResponse http_download(const HttpRequest& req, const std::string& path, const Progress& progress, bool,
                           const SpaceCheck& space) {
    HttpResponse r = http_request(req);
    if (!r.ok()) return r;
    if ((space && !space(r.body.size(), r.body.size(), r.error)) || !write_file_atomic(path, r.body)) r.status = -1;
    else if (progress) progress(r.body.size(), r.body.size());
    return r;
}
void run_async(std::function<void()> job, int) { job(); }
void request_redraw() {}
std::string describe_failure(const HttpResponse& r) { return r.error; }
}

namespace pal {
bool installed() { return false; }
const Services& services() { static Services s; return s; }
}

int main() {
    char tmpl[] = "/tmp/zluncher-tests-XXXXXX";
    const char* dir = mkdtemp(tmpl);
    if (!dir) return 2;
    test::g_temp = dir;
    lib::FsPolicy fs;
    fs.free_space = [](const std::string&, uint64_t& bytes) { bytes = 1ull << 40; return true; };
    lib::fs_configure(fs);
    int run = 0;
    for (const auto& c : test::cases()) {
        const int before = test::g_failures;
        c.fn();
        ++run;
        printf("%s %s\n", test::g_failures == before ? "ok  " : "FAIL", c.name);
    }
    lib::remove_tree(test::g_temp);
    printf("%d tests, %d failed checks\n", run, test::g_failures);
    return test::g_failures ? 1 : 0;
}
