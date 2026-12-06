#include "license_http.hpp"

#include <windows.h>
#include <winhttp.h>
#pragma comment(lib, "Winhttp.lib")

#include <chrono>
#include <cstdlib>
#include <vector>

namespace
{
    // Closes a WinHTTP handle at every exit. Handles here are not owned by a
    // smart pointer because the type is a plain void*, so a small guard keeps the
    // release next to the acquisition instead of spread across return paths.
    struct handle_guard
    {
        HINTERNET handle = nullptr;

        explicit handle_guard( HINTERNET h = nullptr ) noexcept : handle( h )
        {
        }

        ~handle_guard( )
        {
            if ( handle )
                WinHttpCloseHandle( handle );
        }

        handle_guard( const handle_guard& ) = delete;
        handle_guard& operator=( const handle_guard& ) = delete;

        [[nodiscard]] bool valid( ) const noexcept
        {
            return handle != nullptr;
        }
    };

    // Splits a URL into the pieces WinHttpConnect and WinHttpOpenRequest want.
    //
    // A plain parser rather than WinHttpCrackUrl: the endpoint is a compile-time
    // constant under our control, so the only thing this has to get right is not
    // misreading a port or a path. Doing it here keeps the failure visible
    // instead of hidden in an API that reports errors in a struct.
    struct url_parts
    {
        bool valid = false;
        bool secure = true;
        std::wstring host;
        std::wstring path;
        INTERNET_PORT port = 0;
    };

    url_parts split_url( const std::string& url )
    {
        url_parts parts;

        std::string_view rest = url;
        constexpr std::string_view https = "https://";
        constexpr std::string_view http = "http://";

        if ( rest.starts_with( https ) )
        {
            parts.secure = true;
            parts.port = INTERNET_DEFAULT_HTTPS_PORT;
            rest.remove_prefix( https.size( ) );
        }
        else if ( rest.starts_with( http ) )
        {
            // Plain HTTP is accepted only so a local mock can be used during
            // development. Shipping with an http:// endpoint would send license
            // keys in clear text, which the README says plainly.
            parts.secure = false;
            parts.port = INTERNET_DEFAULT_HTTP_PORT;
            rest.remove_prefix( http.size( ) );
        }
        else
        {
            return parts;
        }

        const std::size_t slash = rest.find( '/' );
        std::string_view authority = slash == std::string_view::npos ? rest : rest.substr( 0, slash );
        std::string_view path = slash == std::string_view::npos ? std::string_view{ "/" } : rest.substr( slash );

        if ( authority.empty( ) )
            return parts;

        // An explicit port, if present.
        const std::size_t colon = authority.rfind( ':' );
        if ( colon != std::string_view::npos )
        {
            const std::string_view port_text = authority.substr( colon + 1 );
            const int port = std::atoi( std::string( port_text ).c_str( ) );

            if ( port <= 0 || port > 65535 )
                return parts;

            parts.port = static_cast< INTERNET_PORT >( port );
            authority = authority.substr( 0, colon );
        }

        if ( authority.empty( ) )
            return parts;

        const auto to_wide = []( std::string_view narrow ) -> std::wstring
        {
            if ( narrow.empty( ) )
                return {};

            const int needed = MultiByteToWideChar( CP_UTF8, 0, narrow.data( ), static_cast< int >( narrow.size( ) ), nullptr, 0 );
            if ( needed <= 0 )
                return {};

            std::wstring wide( static_cast< std::size_t >( needed ), L'\0' );
            if ( MultiByteToWideChar( CP_UTF8, 0, narrow.data( ), static_cast< int >( narrow.size( ) ), wide.data( ), needed ) != needed )
                return {};

            return wide;
        };

        parts.host = to_wide( authority );
        parts.path = to_wide( path );

        if ( parts.host.empty( ) || parts.path.empty( ) )
            return parts;

        parts.valid = true;
        return parts;
    }

    // Escapes a string for embedding in a JSON string literal.
    //
    // A license key is user input and reaches this function unchanged. It is
    // already restricted to 256 bytes with no null by the model, but a quote or a
    // backslash would still break the body, so both are escaped along with the
    // control characters JSON forbids.
    std::string json_escape( std::string_view value )
    {
        std::string out;
        out.reserve( value.size( ) + 8 );

        for ( const char c : value )
        {
            switch ( c )
            {
                case '"':  out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\b': out += "\\b"; break;
                case '\f': out += "\\f"; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default:
                    if ( static_cast< unsigned char >( c ) < 0x20 )
                    {
                        // Anything else below space has no short escape, so it is
                        // written as \u00XX.
                        char buffer[ 7 ]{};
                        std::snprintf( buffer, sizeof( buffer ), "\\u%04X", static_cast< unsigned char >( c ) );
                        out += buffer;
                    }
                    else
                    {
                        out += c;
                    }
                    break;
            }
        }

        return out;
    }

    std::string build_body( const licensing::http_config& config, std::string_view key, std::string_view hwid )
    {
        std::string body = "{\"key\":\"";
        body += json_escape( key );
        body += "\",\"hwid\":\"";
        body += json_escape( hwid );
        body += "\",\"product\":\"";
        body += json_escape( config.product );
        body += "\",\"client_version\":\"";
        body += json_escape( config.client_version );
        body += "\"}";

        return body;
    }
}

namespace licensing
{
    http_provider::parsed_response http_provider::parse( std::string_view body )
    {
        parsed_response out;

        const auto find_string = [&]( std::string_view field ) -> std::string
        {
            // Looks for "field" then the colon then the opening quote. The field
            // name is matched with its quotes so that a value containing the word
            // does not satisfy the search.
            std::string needle = "\"";
            needle += field;
            needle += "\"";

            const std::size_t at = body.find( needle );
            if ( at == std::string_view::npos )
                return {};

            std::size_t cursor = at + needle.size( );

            while ( cursor < body.size( ) && ( body[ cursor ] == ' ' || body[ cursor ] == '\t' || body[ cursor ] == ':' ) )
                ++cursor;

            if ( cursor >= body.size( ) || body[ cursor ] != '"' )
                return {};

            ++cursor;

            std::string value;

            while ( cursor < body.size( ) )
            {
                const char c = body[ cursor ];

                if ( c == '\\' )
                {
                    if ( cursor + 1 >= body.size( ) )
                        return {};

                    const char escaped = body[ cursor + 1 ];
                    cursor += 2;

                    switch ( escaped )
                    {
                        case 'n': value += '\n'; break;
                        case 't': value += '\t'; break;
                        case 'r': value += '\r'; break;
                        case 'b': value += '\b'; break;
                        case 'f': value += '\f'; break;
                        // A \u escape is skipped rather than decoded. Every field
                        // this reads is ASCII, and decoding would mean handling
                        // surrogate pairs for no gain.
                        case 'u':
                            if ( cursor + 4 > body.size( ) )
                                return {};
                            cursor += 4;
                            break;
                        default: value += escaped; break;
                    }

                    continue;
                }

                if ( c == '"' )
                {
                    out.well_formed = true;
                    return value;
                }

                value += c;
                ++cursor;
            }

            return {};
        };

        out.status = find_string( "status" );
        out.message = find_string( "message" );
        out.expires_at = find_string( "expires_at" );
        out.tier = find_string( "tier" );

        // well_formed is set by any successful field read, so a body that is not
        // an object at all -- an HTML error page from a proxy, for example --
        // leaves it false and becomes a transport failure below.
        return out;
    }

    result http_provider::to_result( const parsed_response& response )
    {
        if ( !response.well_formed )
        {
            return { status::network_error,
                     "Resposta inesperada do serviço de keys.",
                     {} };
        }

        // The server's own words where it gave any, so a refusal reads as the
        // reason rather than as a generic failure.
        const std::string message = response.message.empty( ) ? std::string( "Não foi possível validar a key." ) : response.message;

        if ( response.status == "authorized" )
        {
            // An authorization with no expiry would be accepted and then displayed
            // as a licence with no end. The service always sends one, so its
            // absence means the response is not the one this code expects.
            if ( response.expires_at.empty( ) )
            {
                return { status::network_error,
                         "O serviço autorizou sem informar validade.",
                         {} };
            }

            return { status::authorized, message, response.expires_at };
        }

        if ( response.status == "expired" )
            return { status::expired, message, {} };

        if ( response.status == "invalid_key" )
            return { status::invalid_key, message, {} };

        if ( response.status == "not_configured" )
            return { status::not_configured, message, {} };

        // Anything else, including network_error from the server, is a failure to
        // reach a verdict. A status this code does not know must not be read as
        // permission.
        return { status::network_error, message, {} };
    }

    result http_provider::validate( std::string_view key, std::string_view hwid )
    {
        // A deadline for the whole exchange, enforced here rather than by
        // WinHttpSetTimeouts.
        //
        // WinHTTP's four timeouts apply per phase -- resolve, connect, send, and
        // then receive between individual reads. None of them bounds the total.
        // Measured against the deployed service: a call takes about 330 ms, and
        // setting every WinHTTP timeout to 72 ms did not cut it, because each
        // phase individually finished inside its own limit. The interface needs a
        // bound on the whole call, since the frame that starts it is frozen until
        // it returns, so the clock is checked between phases and while reading.
        const auto deadline = std::chrono::steady_clock::now( ) + std::chrono::milliseconds( config_.timeout_ms );

        const auto out_of_time = [&]( )
        {
            return std::chrono::steady_clock::now( ) >= deadline;
        };

        const url_parts parts = split_url( config_.endpoint );

        if ( !parts.valid )
        {
            // A misconfigured endpoint is a build-time mistake, and saying so is
            // more useful than a generic network error.
            return { status::not_configured,
                     "O endereço do serviço de keys é inválido.",
                     {} };
        }

        handle_guard session( WinHttpOpen( L"rave-launcher/1.0",
                                           WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                           WINHTTP_NO_PROXY_NAME,
                                           WINHTTP_NO_PROXY_BYPASS,
                                           0 ) );

        if ( !session.valid( ) )
        {
            return { status::network_error, "Não foi possível iniciar o cliente HTTP.", {} };
        }

        // The per-phase limits stay as a backstop for a single phase that wedges
        // without ever returning -- a connect that hangs is caught here even
        // though the clock below would also notice it, and this way the operating
        // system aborts the socket rather than this code waiting to observe it.
        WinHttpSetTimeouts( session.handle,
                            static_cast< int >( config_.timeout_ms ),
                            static_cast< int >( config_.timeout_ms ),
                            static_cast< int >( config_.timeout_ms ),
                            static_cast< int >( config_.timeout_ms ) );

        handle_guard connection( WinHttpConnect( session.handle, parts.host.c_str( ), parts.port, 0 ) );

        if ( !connection.valid( ) )
        {
            return { status::network_error, "Não foi possível conectar ao serviço de keys.", {} };
        }

        handle_guard request( WinHttpOpenRequest( connection.handle,
                                                  L"POST",
                                                  parts.path.c_str( ),
                                                  nullptr,
                                                  WINHTTP_NO_REFERER,
                                                  WINHTTP_DEFAULT_ACCEPT_TYPES,
                                                  parts.secure ? WINHTTP_FLAG_SECURE : 0 ) );

        if ( !request.valid( ) )
        {
            return { status::network_error, "Não foi possível preparar a requisição.", {} };
        }

        WinHttpSetTimeouts( request.handle,
                            static_cast< int >( config_.timeout_ms ),
                            static_cast< int >( config_.timeout_ms ),
                            static_cast< int >( config_.timeout_ms ),
                            static_cast< int >( config_.timeout_ms ) );

        // TLS validation is deliberately left at its defaults, which reject an
        // unknown CA, a mismatched name and an expired certificate. Nothing here
        // calls WinHttpSetOption with WINHTTP_OPTION_SECURITY_FLAGS: clearing
        // those flags would make the exchange interceptable, and the whole point
        // of the server is that its verdict can be trusted.
        //
        // That matters more here than in most clients. The response decides
        // whether a program opens, so an attacker who can answer as the service
        // can authorize themselves. There is no pinning to a certificate, so a
        // user who has installed a root certificate on their own machine can
        // still intercept this -- the remedy is that the server is the only thing
        // that can issue a key, and a forged "authorized" only unlocks a program
        // the user already has.
        const std::string body = build_body( config_, key, hwid );

        if ( out_of_time( ) )
        {
            return { status::network_error, "O serviço de keys demorou demais para responder.", {} };
        }

        if ( !WinHttpSendRequest( request.handle,
                                  L"Content-Type: application/json; charset=utf-8",
                                  static_cast< DWORD >( -1 ),
                                  const_cast< char* >( body.data( ) ),
                                  static_cast< DWORD >( body.size( ) ),
                                  static_cast< DWORD >( body.size( ) ),
                                  0 ) )
        {
            return { status::network_error, "Não foi possível enviar a requisição.", {} };
        }

        if ( !WinHttpReceiveResponse( request.handle, nullptr ) )
        {
            return { status::network_error, "O serviço de keys não respondeu.", {} };
        }

        if ( out_of_time( ) )
        {
            return { status::network_error, "O serviço de keys demorou demais para responder.", {} };
        }

        DWORD http_status = 0;
        DWORD status_size = sizeof( http_status );
        WinHttpQueryHeaders( request.handle,
                             WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX,
                             &http_status,
                             &status_size,
                             WINHTTP_NO_HEADER_INDEX );

        if ( http_status != 200 )
        {
            // The contract puts verdicts in the body with HTTP 200, so a non-200
            // is not a verdict. It is a proxy, a redirect or an outage.
            return { status::network_error,
                     "O serviço de keys respondeu com um erro.",
                     {} };
        }

        // Read the whole body. The cap is what stops a hostile or broken endpoint
        // from growing this buffer without limit; the real response is under a
        // kilobyte.
        constexpr std::size_t maximum_body = 16 * 1024;
        std::string response_body;

        for ( ;; )
        {
            if ( out_of_time( ) )
            {
                return { status::network_error, "O serviço de keys demorou demais para responder.", {} };
            }

            // WinHttpQueryDataAvailable blocks until data arrives or its receive
            // timeout expires, and that timeout restarts with every read. A server
            // that trickles one byte at a time would therefore keep this loop
            // alive forever without ever tripping a per-phase limit. The clock
            // check above is what actually bounds it; the timeout below is what
            // keeps the call from waiting a full second to notice.
            const auto remaining = std::chrono::duration_cast< std::chrono::milliseconds >( deadline - std::chrono::steady_clock::now( ) );

            if ( remaining.count( ) <= 0 )
            {
                return { status::network_error, "O serviço de keys demorou demais para responder.", {} };
            }

            const int slice = static_cast< int >( remaining.count( ) < 1000 ? remaining.count( ) : 1000 );

            WinHttpSetTimeouts( request.handle,
                                static_cast< int >( config_.timeout_ms ),
                                static_cast< int >( config_.timeout_ms ),
                                static_cast< int >( config_.timeout_ms ),
                                slice );

            DWORD available = 0;

            if ( !WinHttpQueryDataAvailable( request.handle, &available ) )
            {
                // A receive timeout surfaces here as a failure. It means the
                // deadline passed without the body completing, which is the
                // outcome the caller needs to distinguish from a real verdict --
                // and either way it is not one, so the message is accurate.
                return { status::network_error, "A resposta do serviço foi interrompida.", {} };
            }

            if ( available == 0 )
                break;

            if ( response_body.size( ) + available > maximum_body )
                return { status::network_error, "A resposta do serviço é grande demais.", {} };

            const std::size_t offset = response_body.size( );
            response_body.resize( offset + available );

            DWORD read = 0;

            if ( !WinHttpReadData( request.handle, response_body.data( ) + offset, available, &read ) )
                return { status::network_error, "Não foi possível ler a resposta.", {} };

            response_body.resize( offset + read );

            if ( read == 0 )
                break;
        }

        return to_result( parse( response_body ) );
    }
}
