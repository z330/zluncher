#include "tests/test.h"
#include "net/http.h"
#include "pal/services.h"
#include "core/fs.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <vector>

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
}

namespace lib {
HttpResponse http_request(const HttpRequest&) {
    HttpResponse r;
    r.status = -1;
    r.error = "offline test";
    return r;
}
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
