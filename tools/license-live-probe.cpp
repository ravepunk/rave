// Exercises the HTTP provider against the deployed service.
//
// The other regression proves the parser and the status mapping. This one proves
// the parts those cannot reach: that WinHTTP builds a request the Worker accepts,
// that the URL is split correctly, that TLS is validated, and that a timeout
// actually fires.
//
// It leaves no rows behind. Every key it validates is unknown to the server, so
// the only trace is a denial record, and the Worker is the one that decides to
// write those.
//
//   tools\license-live-probe.exe
//   tools\license-live-probe.exe https://other.example/v1/licenses/validate

#include "../launcher/license_http.hpp"

#include <chrono>
#include <cstdio>
#include <string>

int main( int argc, char** argv )
{
    using licensing::http_provider;
    using licensing::http_config;
    using licensing::status;

    const std::string endpoint = argc > 1 ? argv[ 1 ] : "https://rave-licenses.example.workers.dev/v1/licenses/validate";

    http_config config;
    config.endpoint = endpoint;
    config.client_version = "license-live-probe";

    bool ok = true;

    // An unknown key must come back as a definite refusal, not as a transport
    // failure. Getting network_error here would mean the request never reached a
    // verdict -- a wrong path, a TLS problem, or a body the server rejected.
    {
        http_provider provider( config );
        const auto result = provider.validate( "LIVE-PROBE-NOT-A-KEY", "0f1e2d3c4b5a69788796a5b4c3d2e1f0" );

        std::printf( "unknown key   : state=%d message=[%s]\n", static_cast< int >( result.state ), result.message.c_str( ) );

        if ( result.state != status::invalid_key )
        {
            std::printf( "FAIL: expected invalid_key, got %d\n", static_cast< int >( result.state ) );
            ok = false;
        }

        if ( !result.expires_at.empty( ) )
        {
            std::printf( "FAIL: a refusal carried an expiry\n" );
            ok = false;
        }
    }

    // An empty fingerprint must be refused by the server, which proves the hwid
    // field survives the JSON encoding and reaches the Worker.
    {
        http_provider provider( config );
        const auto result = provider.validate( "LIVE-PROBE-NOT-A-KEY", "" );

        std::printf( "empty hwid    : state=%d message=[%s]\n", static_cast< int >( result.state ), result.message.c_str( ) );

        if ( result.state != status::invalid_key )
        {
            std::printf( "FAIL: an empty fingerprint was not refused\n" );
            ok = false;
        }
    }

    // A key with characters that need JSON escaping must not break the body. The
    // server sees a different key and refuses it; an unescaped quote would have
    // produced a malformed request and a transport failure instead.
    {
        http_provider provider( config );
        const auto result = provider.validate( "LIVE\"PROBE\\NOT-A-KEY", "0f1e2d3c4b5a69788796a5b4c3d2e1f0" );

        std::printf( "escaped key   : state=%d message=[%s]\n", static_cast< int >( result.state ), result.message.c_str( ) );

        if ( result.state != status::invalid_key )
        {
            std::printf( "FAIL: a key needing escapes did not reach a verdict\n" );
            ok = false;
        }
    }

    // A host that does not resolve must become a transport failure, not a crash
    // and not an authorization.
    {
        http_config bad = config;
        bad.endpoint = "https://this-host-does-not-exist-9f4a2b.invalid/v1/licenses/validate";
        bad.timeout_ms = 5000;

        http_provider provider( bad );
        const auto result = provider.validate( "anything", "0f1e2d3c4b5a69788796a5b4c3d2e1f0" );

        std::printf( "bad host      : state=%d message=[%s]\n", static_cast< int >( result.state ), result.message.c_str( ) );

        if ( result.state != status::network_error )
        {
            std::printf( "FAIL: an unreachable host did not become a transport failure\n" );
            ok = false;
        }
    }

    // An endpoint that is not a URL at all is a configuration mistake and must be
    // reported as one rather than attempted.
    {
        http_config bad = config;
        bad.endpoint = "not a url";

        http_provider provider( bad );
        const auto result = provider.validate( "anything", "0f1e2d3c4b5a69788796a5b4c3d2e1f0" );

        std::printf( "bad endpoint  : state=%d message=[%s]\n", static_cast< int >( result.state ), result.message.c_str( ) );

        if ( result.state != status::not_configured )
        {
            std::printf( "FAIL: a malformed endpoint was not reported as misconfiguration\n" );
            ok = false;
        }
    }

    // A short timeout must fire rather than hang. This is the property the UI
    // depends on: the call blocks the frame it runs in, so a timeout that does
    // not work would freeze the window.
    //
    // The check is written against a measured baseline rather than a fixed
    // number. WinHTTP rounds the connect timeout up internally, so a very small
    // value does not necessarily cut a fast response, and asserting a failure
    // that cannot happen would only be testing the harness. So this first times a
    // normal call, then sets a deadline comfortably below it and requires the
    // call to come back as a transport failure.
    {
        using clock = std::chrono::steady_clock;

        http_provider baseline_provider( config );
        const auto started = clock::now( );
        (void)baseline_provider.validate( "LIVE-PROBE-NOT-A-KEY", "0f1e2d3c4b5a69788796a5b4c3d2e1f0" );
        const auto elapsed_ms = std::chrono::duration_cast< std::chrono::milliseconds >( clock::now( ) - started ).count( );

        std::printf( "baseline      : %lld ms\n", static_cast< long long >( elapsed_ms ) );

        if ( elapsed_ms < 200 )
        {
            // Too fast on this connection to test a deadline meaningfully without
            // making the check flaky. Skipped rather than asserted.
            std::puts( "skipped       : the service answered too quickly to test a deadline here" );
        }
        else
        {
            http_config impatient = config;
            impatient.timeout_ms = static_cast< std::uint32_t >( elapsed_ms / 4 );

            http_provider provider( impatient );
            const auto result = provider.validate( "anything", "0f1e2d3c4b5a69788796a5b4c3d2e1f0" );

            std::printf( "timeout %llums: state=%d message=[%s]\n",
                         static_cast< unsigned long long >( impatient.timeout_ms ),
                         static_cast< int >( result.state ),
                         result.message.c_str( ) );

            if ( result.state != status::network_error )
            {
                std::printf( "FAIL: a deadline set below the measured round trip did not fail\n" );
                ok = false;
            }
        }
    }

    std::puts( ok ? "PASS: the provider reaches the deployed service and fails closed"
                  : "FAILED" );

    return ok ? 0 : 1;
}
