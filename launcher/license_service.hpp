#pragma once
#include "license_http.hpp"

namespace licensing
{
    inline http_config production_config()
    {
        http_config config;
        config.endpoint = "https://rave-licenses.example.workers.dev/v1/licenses/validate";
        config.product = "rave";
        config.client_version = "licensed-startup-v1";
        return config;
    }
}
