// Drives the exact path the launcher takes, against the deployed service.
//
// The launcher itself has a window and needs a click. This exercises everything
// behind that click: the same access_model, the same http_provider, the same
// endpoint, and the same machine fingerprint read from the registry. What it
// cannot cover is the button and the ImGui frame, which the desktop regression
// covers separately.
//
// It writes a real activation against the key it is given, then removes it. Pass
// a key:
//
//   tools\license-e2e.exe <sua-key-de-teste>

#include "../launcher/license_http.hpp"
#include "../launcher/license.hpp"
#include "../launcher/hwid.hpp"

#include <cstdio>
#include <string>

int main( int argc, char** argv )
{
    using licensing::access_model;
    using licensing::http_config;
    using licensing::http_provider;
    using licensing::status;

    if ( argc < 2 )
    {
        std::puts( "usage: license-e2e <key>" );
        return 2;
    }

    const std::string key = argv[ 1 ];

    http_config config;
    config.endpoint = "https://rave-licenses.example.workers.dev/v1/licenses/validate";
    config.product = "rave";
    config.client_version = "e2e";

    http_provider provider( config );

    // development_access is false: this asserts the licence path decides, not the
    // build policy. The launcher currently runs with it true, and that is exactly
    // why this has to be false here -- otherwise every assertion below would pass
    // for the wrong reason.
    access_model access( provider, false );

    const std::string hwid = hwid::machine_guid( );
    access.set_hwid( hwid );

    std::printf( "key            : %s\n", key.c_str( ) );
    std::printf( "hwid           : %s\n", hwid.c_str( ) );
    std::printf( "development    : %s\n", access.development_mode( ) ? "yes" : "no" );
    std::printf( "can launch now : %s\n", access.can_launch( ) ? "yes" : "no" );
    std::puts( "" );

    bool ok = true;

    // Before a successful validation, a build without development access must not
    // allow a launch.
    if ( access.can_launch( ) )
    {
        std::puts( "FAIL: a launch was allowed before any key was validated" );
        ok = false;
    }

    const bool accepted = access.validate( key );
    const auto& state = access.current( );

    std::printf( "validate       : %s\n", accepted ? "accepted" : "refused" );
    std::printf( "state          : %d\n", static_cast< int >( state.state ) );
    std::printf( "message        : %s\n", state.message.c_str( ) );
    std::printf( "expires_at     : %s\n", state.expires_at.empty( ) ? "(none)" : state.expires_at.c_str( ) );
    std::printf( "can launch now : %s\n", access.can_launch( ) ? "yes" : "no" );

    if ( state.state != status::authorized )
    {
        std::printf( "\nFAIL: the key was not authorized (state %d)\n", static_cast< int >( state.state ) );
        return 1;
    }

    if ( !access.can_launch( ) )
    {
        std::puts( "\nFAIL: authorized but the launch is still blocked" );
        ok = false;
    }

    if ( state.expires_at.empty( ) )
    {
        std::puts( "\nFAIL: authorized without an expiry to display" );
        ok = false;
    }

    // A key that is not in the database must revoke the authorization that is
    // currently held. This is the behaviour the model commits to and the reason a
    // failed attempt cannot leave the program unlocked.
    if ( access.validate( "E2E-DEFINITELY-NOT-A-KEY" ) )
    {
        std::puts( "\nFAIL: an unknown key was accepted" );
        ok = false;
    }

    if ( access.can_launch( ) )
    {
        std::puts( "\nFAIL: a refused attempt left the launch allowed" );
        ok = false;
    }

    if ( !access.current( ).expires_at.empty( ) )
    {
        std::puts( "\nFAIL: a refusal kept the previous expiry date" );
        ok = false;
    }

    std::puts( ok ? "\nPASS: the launcher path authorizes a real key and revokes on a failed attempt"
                  : "\nFAILED" );

    return ok ? 0 : 1;
}
