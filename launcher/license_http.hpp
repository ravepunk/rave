#pragma once

#include "license.hpp"

#include <cstdint>
#include <string>
#include <string_view>

// The provider that talks to the license service.
//
// It implements the same `licensing::provider` contract as the local test
// provider, so `access_model` cannot tell the two apart and the policy above it
// does not change.
//
// Two behaviours are worth knowing before reading the code:
//
//   Any failure that is not a clear verdict from the server becomes
//   `network_error`, never `authorized`. A server that is down must not open the
//   program.
//
//   The response is parsed with a small scanner rather than a JSON library. The
//   shapes involved are four fields at the top level, and a dependency would add
//   build weight to a launcher that currently links only what Windows provides.
//   The parser is written to fail closed: anything it does not understand is a
//   transport failure.
namespace licensing
{
    struct http_config
    {
        // Full URL of the validate endpoint. No trailing slash.
        std::string endpoint;

        // Sent as product so the server can distinguish clients if more than one
        // ever uses the service. Not a secret.
        std::string product{ "rave" };

        // Free-form, for diagnosing a version mismatch from the server side.
        std::string client_version;

        // Milliseconds for the whole exchange, connect through body.
        //
        // The value is the user's patience, not a network property: this runs
        // while somebody is looking at a button they just pressed. Ten seconds is
        // long enough for a slow mobile connection and short enough that a hung
        // endpoint does not look like a crash.
        std::uint32_t timeout_ms = 10000;
    };

    class http_provider final : public provider
    {
    public:
        explicit http_provider( http_config config ) : config_( std::move( config ) )
        {
        }

        result validate( std::string_view key, std::string_view hwid ) override;

        // Exposed for the regression test, which drives the parser and the
        // response-to-status mapping without a network.
        struct parsed_response
        {
            bool well_formed = false;
            std::string status;
            std::string message;
            std::string expires_at;
            std::string tier;
        };

        [[nodiscard]] static parsed_response parse( std::string_view body );

        [[nodiscard]] static result to_result( const parsed_response& response );

    private:
        http_config config_;
    };
}
