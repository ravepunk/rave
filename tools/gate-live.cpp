#include "../launcher/license_http.hpp"
#include "../launcher/license.hpp"
#include "../launcher/hwid.hpp"
#include <cstdio>
int main() {
    licensing::http_config c;
    c.endpoint = "https://rave-licenses.example.workers.dev/v1/licenses/validate";
    c.client_version = "gate";
    licensing::http_provider p(c);
    // Exatamente como o launcher monta agora: sem desenvolvimento, sem bypass.
    licensing::access_model access(p, false);
    access.set_hwid(hwid::machine_guid());
    printf("sem validar      -> can_launch=%s\n", access.can_launch() ? "SIM" : "nao");
    access.validate("123");
    printf("com key '123'    -> can_launch=%s  (%s)\n", access.can_launch() ? "SIM" : "nao", access.current().message.c_str());
    access.validate("admin");
    printf("com key 'admin'  -> can_launch=%s  (%s)\n", access.can_launch() ? "SIM" : "nao", access.current().message.c_str());
    access.validate("rave");
    printf("com key 'rave'   -> can_launch=%s  (%s)\n", access.can_launch() ? "SIM" : "nao", access.current().message.c_str());
    return 0;
}
