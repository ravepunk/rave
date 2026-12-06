// No network, real keys or process launches are involved in these policy tests.
#include "../launcher/license.hpp"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>

namespace
{
    class fake_provider final : public licensing::provider
    {
    public:
        licensing::result response{ licensing::status::authorized, "Acesso autorizado.", "2027-01-01T00:00:00Z" };
        std::string received;
        std::string received_hwid;
        int calls = 0;
        bool throw_error = false;

        licensing::result validate( std::string_view key, std::string_view hwid ) override
        {
            ++calls;
            received.assign( key );
            received_hwid.assign( hwid );
            if ( throw_error )
                throw std::runtime_error( "transport fixture" );
            return response;
        }
    };
}

int main( )
{
    using licensing::status;
    licensing::unconfigured_provider pending;
    assert( pending.validate( "any-key", "hwid" ).state == status::not_configured );
    licensing::access_model production_pending( pending, false );
    assert( !production_pending.development_mode( ) );
    assert( !production_pending.can_launch( ) );
    assert( !production_pending.validate( "any-key" ) );
    assert( production_pending.current( ).state == status::not_configured );
    assert( !production_pending.can_launch( ) );

    // Development access never masquerades as an accepted license.
    licensing::access_model development( pending );
    assert( development.development_mode( ) && development.can_launch( ) );
    assert( !development.validate( "any-key" ) );
    assert( development.current( ).state == status::not_configured );
    assert( development.can_launch( ) );

    fake_provider api;
    licensing::access_model production( api, false );
    assert( !production.can_launch( ) );
    assert( !production.validate( "" ) );
    assert( !production.validate( " \t\r\n\f\v" ) );
    assert( production.current( ).state == status::invalid_key && api.calls == 0 );
    assert( !production.validate( std::string( 257, 'x' ) ) );
    assert( !production.validate( std::string_view( "abc\0def", 7 ) ) );
    assert( api.calls == 0 );

    // The fingerprint is carried through to the provider unchanged, and an
    // unset one arrives as empty rather than as a fabricated value.
    production.set_hwid( "0f1e2d3c-4b5a-6978-8796-a5b4c3d2e1f0" );
    assert( production.hwid( ) == "0f1e2d3c-4b5a-6978-8796-a5b4c3d2e1f0" );
    assert( production.validate( "hwid-fixture" ) );
    assert( api.received_hwid == "0f1e2d3c-4b5a-6978-8796-a5b4c3d2e1f0" );
    production.set_hwid( "" );
    assert( production.validate( "hwid-fixture" ) );
    assert( api.received_hwid.empty( ) );

    // Normalize only edges: preserve case, punctuation and interior characters.
    assert( production.validate( " \tRaVe-aB C_42\r\n" ) );
    assert( api.received == "RaVe-aB C_42" );
    assert( production.current( ).state == status::authorized );
    assert( production.current( ).expires_at == "2027-01-01T00:00:00Z" );
    assert( production.can_launch( ) );
    assert( production.validate( std::string( 256, 'x' ) ) );
    assert( api.received.size( ) == 256 );

    // Every negative result must revoke an earlier authorization.
    for ( const auto denied : { status::invalid_key, status::expired, status::network_error, status::not_configured } )
    {
        api.response.state = status::authorized;
        assert( production.validate( "valid-fixture" ) && production.can_launch( ) );
        api.response.state = denied;
        assert( !production.validate( "denied-fixture" ) );
        assert( production.current( ).state == denied );
        assert( production.current( ).expires_at.empty( ) );
        assert( !production.can_launch( ) );
    }

    api.response.state = status::authorized;
    assert( production.validate( "valid-fixture" ) );
    assert( !production.validate( " " ) && !production.can_launch( ) );
    assert( production.validate( "valid-fixture" ) );
    assert( !production.validate( std::string( 257, 'x' ) ) && !production.can_launch( ) );
    assert( production.validate( "valid-fixture" ) );
    api.throw_error = true;
    assert( !production.validate( "request-fixture" ) );
    assert( production.current( ).state == status::network_error && !production.can_launch( ) );
    assert( !production.current( ).message.empty( ) && production.current( ).expires_at.empty( ) );

    // The local test provider reads its accepted keys from the environment, so
    // the binary carries no working key. With nothing configured it must refuse
    // rather than fall open.
    _putenv_s( "RAVE_TEST_KEYS", "" );
    licensing::local_test_provider unset;
    assert( !unset.configured( ) );
    assert( unset.validate( "123", "hwid" ).state == status::not_configured );

    _putenv_s( "RAVE_TEST_KEYS", "123,admin" );
    licensing::local_test_provider local;
    assert( local.configured( ) );
    assert( local.validate( "123", "0f1e2d3c-4b5a-6978-8796-a5b4c3d2e1f0" ).state == status::authorized );
    assert( local.validate( "admin", "" ).state == status::authorized );
    assert( local.validate( "124", "hwid" ).state == status::invalid_key );
    assert( local.validate( "", "hwid" ).state == status::invalid_key );

    // A hand-written list with spaces behaves as intended.
    _putenv_s( "RAVE_TEST_KEYS", " 123 , admin " );
    licensing::local_test_provider spaced;
    assert( spaced.validate( "123", "hwid" ).state == status::authorized );
    assert( spaced.validate( "admin", "hwid" ).state == status::authorized );

    // A test key authorizes but must not report an entitlement date, so the
    // interface cannot present it as a licensed session.
    _putenv_s( "RAVE_TEST_KEYS", "123" );
    licensing::local_test_provider test_keys;
    licensing::access_model local_production( test_keys, false );
    assert( !local_production.can_launch( ) );
    assert( local_production.validate( "123" ) );
    assert( local_production.can_launch( ) );
    assert( local_production.current( ).expires_at.empty( ) );

    _putenv_s( "RAVE_TEST_KEYS", "" );

    std::puts( "PASS: unconfigured provider denies, explicit development access, trim/limits, authorization revocation, API failure, expiry result, hwid passthrough, environment-gated test keys" );
}
