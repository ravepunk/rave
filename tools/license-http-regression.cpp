// Tests the response handling of the HTTP provider without a network.
//
// The transport cannot be exercised here, but the two parts that decide access
// can: the parser, and the mapping from a parsed response to a licensing status.
// Those are where a mistake opens the program when it should not, so they are the
// parts worth pinning down.
//
// The rule the whole file is built around: only an explicit, well-formed
// "authorized" with an expiry may authorize. Everything else -- a truncated body,
// an HTML error page, a status nobody has seen -- is a failure to reach a verdict,
// and a failure to reach a verdict must not open the program.

#include "../launcher/license_http.hpp"

#include <cassert>
#include <cstdio>
#include <string>

namespace
{
    using licensing::http_provider;
    using licensing::status;

    void expect_status( const char* name, std::string_view body, status expected )
    {
        const auto parsed = http_provider::parse( body );
        const auto result = http_provider::to_result( parsed );

        if ( result.state != expected )
        {
            std::printf( "FAIL: %s -- expected state %d, got %d (status field was \"%s\")\n",
                         name,
                         static_cast< int >( expected ),
                         static_cast< int >( result.state ),
                         parsed.status.c_str( ) );
            std::abort( );
        }
    }
}

int main( )
{
    // The exact shape the deployed service returns. Field order is the server's;
    // the parser must not depend on it.
    {
        const auto parsed = http_provider::parse(
            R"({"status":"authorized","tier":"standard","expires_at":"2027-01-05T14:44:33.986Z","message":"Licença válida."})" );

        assert( parsed.well_formed );
        assert( parsed.status == "authorized" );
        assert( parsed.tier == "standard" );
        assert( parsed.expires_at == "2027-01-05T14:44:33.986Z" );
        assert( parsed.message == "Licença válida." );
    }

    // Order must not matter.
    {
        const auto parsed = http_provider::parse(
            R"({"expires_at":"2027-01-05T00:00:00Z","message":"ok","status":"authorized"})" );

        assert( parsed.status == "authorized" );
        assert( parsed.expires_at == "2027-01-05T00:00:00Z" );
        assert( parsed.message == "ok" );
    }

    // Whitespace around the colon is allowed.
    {
        const auto parsed = http_provider::parse( R"({ "status" : "expired" , "message" : "acabou" })" );
        assert( parsed.status == "expired" );
        assert( parsed.message == "acabou" );
    }

    // An authorized response authorizes.
    expect_status( "authorized with expiry",
                   R"({"status":"authorized","expires_at":"2027-01-05T00:00:00Z","message":"ok"})",
                   status::authorized );

    // Authorization without an expiry is not authorization. The server always
    // sends one, so its absence means this is not the response expected, and a
    // licence with no end must not be granted on a malformed reply.
    expect_status( "authorized without expiry",
                   R"({"status":"authorized","message":"ok"})",
                   status::network_error );

    // Every refusal maps to itself, and the server's wording survives.
    expect_status( "invalid key", R"({"status":"invalid_key","message":"Key não reconhecida."})", status::invalid_key );
    expect_status( "expired", R"({"status":"expired","message":"Esta licença expirou."})", status::expired );
    expect_status( "not configured", R"({"status":"not_configured","message":"sem serviço"})", status::not_configured );

    // A server that reports its own transport failure is a failure to reach a
    // verdict, not a verdict.
    expect_status( "server network error", R"({"status":"network_error","message":"Serviço indisponível."})", status::network_error );

    // An unknown status is not permission. This is the case a future server
    // version would introduce, and it has to fail closed.
    expect_status( "unknown status", R"({"status":"trial","message":"novo"})", status::network_error );
    expect_status( "empty status", R"({"status":"","message":""})", status::network_error );

    // Bodies that are not the expected object at all.
    expect_status( "empty body", "", status::network_error );
    expect_status( "not json", "OK", status::network_error );
    expect_status( "html error page", "<html><body>502 Bad Gateway</body></html>", status::network_error );
    expect_status( "json array", R"(["authorized"])", status::network_error );
    expect_status( "truncated", R"({"status":"author",)", status::network_error );
    expect_status( "unterminated string", R"({"status":"authorized)", status::network_error );

    // A value that contains a colon or looks like a field name must not confuse
    // the scanner into reading the wrong field.
    {
        const auto parsed = http_provider::parse(
            R"({"message":"status: authorized","status":"invalid_key"})" );

        assert( parsed.status == "invalid_key" );
        assert( parsed.message == "status: authorized" );
    }

    // Escapes are decoded for the fields that can contain them, so a message with
    // an accent or a quote still reads correctly.
    {
        const auto parsed = http_provider::parse(
            R"({"status":"invalid_key","message":"não \"reconhecida\"\n\ttente de novo"})" );

        assert( parsed.status == "invalid_key" );
        assert( parsed.message == "não \"reconhecida\"\n\ttente de novo" );
    }

    // A \u escape is skipped rather than decoded. Every field the provider reads
    // is ASCII, and this asserts the skip does not swallow the closing quote.
    {
        const auto parsed = http_provider::parse(
            R"({"status":"invalid_key","message":"a\u00e9b"})" );

        assert( parsed.status == "invalid_key" );
        assert( parsed.message == "ab" );
    }

    // The refusal message reaches the interface, so a user sees the server's
    // reason rather than a generic failure.
    {
        const auto parsed = http_provider::parse(
            R"({"status":"invalid_key","message":"Esta key já está ativa em outra máquina."})" );
        const auto result = http_provider::to_result( parsed );

        assert( result.state == status::invalid_key );
        assert( result.message == "Esta key já está ativa em outra máquina." );
        assert( result.expires_at.empty( ) );
    }

    // A refusal must never carry an expiry, even if the body contains one. The
    // interface shows that field, and a date next to a rejection would read as a
    // valid licence.
    {
        const auto parsed = http_provider::parse(
            R"({"status":"expired","expires_at":"2027-01-05T00:00:00Z","message":"expirada"})" );
        const auto result = http_provider::to_result( parsed );

        assert( result.state == status::expired );
        assert( result.expires_at.empty( ) );
    }

    // A well-formed body with no message still produces something a user can act
    // on rather than an empty line.
    {
        const auto parsed = http_provider::parse( R"({"status":"invalid_key"})" );
        const auto result = http_provider::to_result( parsed );

        assert( result.state == status::invalid_key );
        assert( !result.message.empty( ) );
    }

    std::puts( "PASS: response parsing, status mapping, and fail-closed behaviour" );
    return 0;
}
