#pragma once

#include <cstddef>
#include <cstdlib>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace licensing
{
    enum class status
    {
        not_configured,
        invalid_key,
        expired,
        network_error,
        authorized
    };

    struct result
    {
        status state = status::not_configured;
        std::string message;
        // Optional display value supplied by the provider, in UTC ISO 8601.
        // The provider must reject an expired entitlement before returning authorized.
        std::string expires_at;
    };

    class provider
    {
    public:
        virtual ~provider( ) = default;

        // The machine fingerprint travels with the key because the policy is one
        // machine per key, and the server cannot enforce that without knowing
        // which machine is asking. An empty hwid means the caller could not read
        // one: a provider must decide whether to refuse or to validate the key
        // without binding it, and must not silently treat it as a match.
        virtual result validate( std::string_view key, std::string_view hwid ) = 0;
    };

    // No mock key or successful local validation: this is the future API boundary.
    class unconfigured_provider final : public provider
    {
    public:
        result validate( std::string_view, std::string_view ) override
        {
            return { status::not_configured,
                     "O serviço de keys ainda não foi configurado.", {} };
        }
    };

    // Development-only stand-in for the real service.
    //
    // The accepted keys are read from the RAVE_TEST_KEYS environment variable at
    // construction, never compiled in. A key embedded in the binary is readable
    // with `strings` in seconds, and a test key that survives into a distribution
    // build is an open door; keeping the list in the environment means the
    // executable carries no working key at all.
    //
    // This is a separate provider rather than a branch inside the real one so
    // that the production path cannot inherit its behaviour by accident. A build
    // that ships the real provider does not link this class.
    //
    // It is still a deliberate weakening and must not be selected in a
    // distribution build. `development_access` on the model is the separate,
    // stronger switch: it lets the program open with no key at all.
    class local_test_provider final : public provider
    {
    public:
        local_test_provider( )
        {
            // _dupenv_s rather than getenv: it allocates and reports the length,
            // so a variable containing an embedded null cannot truncate the list
            // silently. The warning getenv raises is about exactly that class of
            // bug, and the list is small enough that the copy costs nothing.
            char* raw = nullptr;
            std::size_t raw_length = 0;

            if ( _dupenv_s( &raw, &raw_length, "RAVE_TEST_KEYS" ) == 0 && raw )
            {
                std::string configured( raw, raw_length > 0 ? raw_length - 1 : 0 );
                free( raw );

                std::size_t start = 0;
                while ( start <= configured.size( ) )
                {
                    const std::size_t comma = configured.find( ',', start );
                    const std::size_t end = comma == std::string::npos ? configured.size( ) : comma;
                    std::string_view entry( configured.data( ) + start, end - start );

                    // Surrounding spaces are ignored so a list written by hand as
                    // "123, admin" behaves as intended.
                    constexpr std::string_view whitespace = " \t\r\n\f\v";
                    const auto first = entry.find_first_not_of( whitespace );

                    if ( first != std::string_view::npos )
                    {
                        entry = entry.substr( first, entry.find_last_not_of( whitespace ) - first + 1 );

                        if ( !entry.empty( ) )
                            keys_.emplace_back( entry );
                    }

                    if ( comma == std::string::npos )
                        break;

                    start = comma + 1;
                }
            }
        }

        [[nodiscard]] bool configured( ) const noexcept
        {
            return !keys_.empty( );
        }

        result validate( std::string_view key, std::string_view hwid ) override
        {
            if ( keys_.empty( ) )
            {
                return { status::not_configured,
                         "Nenhuma key de teste foi definida em RAVE_TEST_KEYS.", {} };
            }

            for ( const std::string& candidate : keys_ )
            {
                if ( candidate == key )
                {
                    // Reported as the local test mode rather than as a licensed
                    // session, so the interface cannot present a test key as a
                    // real entitlement.
                    return { status::authorized,
                             hwid.empty( ) ? "Key de teste local (sem HWID)."
                                           : "Key de teste local (HWID lido).",
                             {} };
                }
            }

            return { status::invalid_key, "Key de teste não reconhecida.", {} };
        }

    private:
        std::vector< std::string > keys_;
    };

    class access_model
    {
    public:
        static constexpr std::size_t maximum_key_bytes = 256;

        // The provider must outlive the model. Development access is an explicit
        // build policy, separate from successful license validation.
        explicit access_model( provider& source, bool development_access = true )
            : source_( source ), development_access_( development_access )
        {
        }

        // The fingerprint is supplied by the caller rather than read here, so the
        // policy class stays free of registry access and remains testable without
        // a machine.
        void set_hwid( std::string value )
        {
            hwid_ = std::move( value );
        }

        [[nodiscard]] const std::string& hwid( ) const noexcept
        {
            return hwid_;
        }

        [[nodiscard]] bool validate( std::string_view key )
        {
            constexpr std::string_view whitespace = " \t\r\n\f\v";
            const auto first = key.find_first_not_of( whitespace );
            if ( first == std::string_view::npos )
            {
                current_ = { status::invalid_key, "Digite sua key para continuar.", {} };
                return false;
            }

            key = key.substr( first, key.find_last_not_of( whitespace ) - first + 1 );
            if ( key.size( ) > maximum_key_bytes || key.find( '\0' ) != std::string_view::npos )
            {
                current_ = { status::invalid_key, "O formato da key é inválido.", {} };
                return false;
            }

            // Revoke any earlier authorization before calling a provider that may
            // fail. No license key is kept, logged or written to disk here.
            current_ = { status::network_error, "Não foi possível validar a key. Tente novamente.", {} };
            try
            {
                result response = source_.validate( key, hwid_ );
                if ( response.state != status::authorized )
                    response.expires_at.clear( );
                current_ = std::move( response );
            }
            catch ( ... )
            {
                // A future transport failure cannot leave an old valid session active.
                return false;
            }
            return current_.state == status::authorized;
        }

        [[nodiscard]] bool can_launch( ) const noexcept
        {
            return development_access_ || current_.state == status::authorized;
        }

        [[nodiscard]] bool development_mode( ) const noexcept
        {
            return development_access_;
        }

        [[nodiscard]] const result& current( ) const noexcept
        {
            return current_;
        }

    private:
        provider& source_;
        bool development_access_;
        std::string hwid_;
        result current_{ status::not_configured, "Nenhuma key foi validada nesta sessão.", {} };
    };
}
