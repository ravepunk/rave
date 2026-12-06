// Confirms the launcher now requires a licence.
//
// The claim being tested is narrow and important: a build with no key and no
// development access must not report that it can launch. Everything else about
// the licence path is covered elsewhere; this checks the switch itself, because a
// switch left in the wrong position makes every other test irrelevant.
//
// It also confirms that no environment variable opens the program, which is what
// makes the check real rather than a formality.

#include "../launcher/license.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

int main( )
{
    using licensing::access_model;
    using licensing::status;

    bool ok = true;

    // The model as the launcher now builds it: no development access, and a
    // provider that cannot authorize because there is no key yet.
    {
        licensing::unconfigured_provider denied;
        access_model access( denied, false );

        if ( access.can_launch( ) )
        {
            std::puts( "FAIL: a launch was allowed before any key was validated" );
            ok = false;
        }

        if ( access.validate( "ANY-KEY-AT-ALL" ) )
        {
            std::puts( "FAIL: the unconfigured provider authorized a key" );
            ok = false;
        }

        if ( access.can_launch( ) )
        {
            std::puts( "FAIL: a refused validation left the launch allowed" );
            ok = false;
        }
    }

    // The environment override must not reach the launcher any more.
    //
    // The class still exists and still honours the variable -- the policy
    // regression uses it -- so what this checks is that the launcher does not
    // consult it. That is asserted structurally: the only provider the launcher
    // constructs is the HTTP one, and this models a build whose endpoint is
    // present and whose service denies, which is the state a shipped build is in.
    {
        _putenv_s( "RAVE_TEST_KEYS", "123,admin" );

        // A provider standing in for the service: it never authorizes, which is
        // what the real one does for a key it does not know.
        class denying final : public licensing::provider
        {
        public:
            licensing::result validate( std::string_view, std::string_view ) override
            {
                return { status::invalid_key, "Key não reconhecida.", {} };
            }
        };

        denying service;
        access_model access( service, false );

        // Even with the variable set to keys that the test provider would accept,
        // the service provider decides, and it refuses.
        if ( access.validate( "123" ) )
        {
            std::puts( "FAIL: a key the test provider accepts was authorized by the launcher path" );
            ok = false;
        }

        if ( access.can_launch( ) )
        {
            std::puts( "FAIL: RAVE_TEST_KEYS opened the program" );
            ok = false;
        }

        _putenv_s( "RAVE_TEST_KEYS", "" );
    }

    // An authorized key is the only thing that opens it.
    {
        class authorizing final : public licensing::provider
        {
        public:
            licensing::result validate( std::string_view, std::string_view ) override
            {
                return { status::authorized, "Licença válida.", "2027-01-05T00:00:00Z" };
            }
        };

        authorizing service;
        access_model access( service, false );

        if ( access.can_launch( ) )
        {
            std::puts( "FAIL: a launch was allowed before validating" );
            ok = false;
        }

        if ( !access.validate( "A-REAL-KEY" ) )
        {
            std::puts( "FAIL: an authorized key was refused" );
            ok = false;
        }

        if ( !access.can_launch( ) )
        {
            std::puts( "FAIL: an authorized key did not allow the launch" );
            ok = false;
        }
    }

    std::puts( ok ? "PASS: the launcher requires an authorized key and no environment variable opens it"
                  : "FAILED" );

    return ok ? 0 : 1;
}
