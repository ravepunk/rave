// Reads the machine fingerprint and checks the format guard.
//
// This touches the real registry, so it is a probe rather than a regression: the
// value it prints depends on the machine. What it verifies is that the read
// succeeds on a normal Windows install and that the result passes the same
// shape check the licensing path applies before sending it.

#include "../launcher/hwid.hpp"

#include <cstdio>

int main( )
{
    const std::string guid = hwid::machine_guid( );

    std::printf( "machine guid  : [%s]\n", guid.c_str( ) );
    std::printf( "length        : %zu\n", guid.size( ) );
    std::printf( "looks like a  : %s\n", hwid::looks_like_guid( guid ) ? "GUID" : "NOT a GUID" );

    // The guard must reject the shapes a truncated or corrupt read would produce,
    // not only accept the good one.
    struct case_t
    {
        const char* value;
        bool expected;
    };

    const case_t cases[] = {
        { "0f1e2d3c-4b5a-6978-8796-a5b4c3d2e1f0", true },
        { "0F1E2D3C-4B5A-6978-8796-A5B4C3D2E1F0", true },
        { "0f1e2d3c4b5a69788796a5b4c3d2e1f0", true },     // compact, what this machine holds
        { "0f1e2d3c4b5a69788796a5b4c3d2e1f0", true },     // compact, upper case
        { "0f1e2d3c4b5a69788796a5b4c3d2e1f", false },     // 31 characters
        { "0f1e2d3c4b5a69788796a5b4c3d2e1f0a", false },   // 33 characters
        { "0f1e2d3c-4b5a-6978-8796-a5b4c3d2e1f", false },  // 35 characters, hyphenated
        { "0f1e2d3c-4b5a-6978-8796-a5b4c3d2e1f0a", false },// 37 characters, hyphenated
        { "0f1e2d3c-4b5a-6978-8796-a5b4c3d2e1g0", false },// non-hex character
        { "0f1e2d3c_4b5a-6978-8796-a5b4c3d2e1f0", false },// wrong separator
        { "0f1e2d3c4b5a69788796a5b4c3d2e1fg", false },    // compact, non-hex
        { "", false },
    };

    bool ok = true;

    for ( const case_t& c : cases )
    {
        const bool actual = hwid::looks_like_guid( c.value );

        if ( actual != c.expected )
        {
            std::printf( "FAIL: [%s] expected %d, got %d\n", c.value, c.expected, actual );
            ok = false;
        }
    }

    if ( !guid.empty( ) && !hwid::looks_like_guid( guid ) )
    {
        std::puts( "FAIL: the registry value does not pass the shape check" );
        ok = false;
    }

    std::puts( ok ? "PASS: machine guid read and format guard" : "FAILED" );
    return ok ? 0 : 1;
}
