#include "../launcher/license_http.hpp"
#include <chrono>
#include <cstdio>
int main() {
    using namespace licensing;
    using clock = std::chrono::steady_clock;
    http_config c; c.endpoint = "https://rave-licenses.example.workers.dev/v1/licenses/validate"; c.client_version = "timing";
    for (int i = 0; i < 5; ++i) {
        http_provider p(c);
        auto t0 = clock::now();
        auto r = p.validate("TIMING-PROBE", "0f1e2d3c4b5a69788796a5b4c3d2e1f0");
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(clock::now() - t0).count();
        printf("call %d: %lld ms state=%d\n", i, (long long)ms, (int)r.state);
    }
    return 0;
}
