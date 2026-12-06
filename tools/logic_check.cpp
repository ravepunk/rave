// Standalone check for the two pieces of logic in this tree that can be tested
// without a Windows target and without MSVC:
//
//   1. decode_ssn()   - the ntdll stub parser in native_api.cpp
//   2. version_from_path() - the client version extractor in offsets_verify.cpp
//
// Both are copied verbatim below with their dependencies stubbed, so a change in
// the originals must be mirrored here. The byte patterns are real: they were
// dumped from ntdll 10.0.19041.4842 on the development host.
//
// Build (any C++20 compiler):  g++ -std=c++20 -O2 tools/logic_check.cpp -o logic_check
// Run:                          ./logic_check

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>

// ---------------------------------------------------------------------------
// 1. decode_ssn, copied from source/framework/memory/native_api.cpp
// ---------------------------------------------------------------------------

namespace
{
    constexpr std::uint64_t module_base = 0x100000;
    constexpr std::uint64_t module_end = 0x200000;

    [[nodiscard]] bool in_module( std::uint64_t address, std::uint64_t base, std::uint64_t end ) noexcept
    {
        return address >= base && address < end;
    }

    [[nodiscard]] bool decode_ssn(
        std::uint64_t stub,
        std::uint64_t base,
        std::uint64_t end,
        std::uint32_t& ssn_out,
        std::uint64_t& syscall_out ) noexcept
    {
        const auto* p = reinterpret_cast< const std::uint8_t* >( stub );

        if ( p[ 0 ] != 0x4C || p[ 1 ] != 0x8B || p[ 2 ] != 0xD1 )
            return false;

        std::size_t i = 3;
        std::uint32_t ssn = 0;

        if ( p[ i ] == 0xB8 )
        {
            std::memcpy( &ssn, p + i + 1, sizeof( ssn ) );
            i += 5;
        }
        else if ( p[ i ] == 0x66 && p[ i + 1 ] == 0xB8 )
        {
            std::uint16_t narrow = 0;
            std::memcpy( &narrow, p + i + 2, sizeof( narrow ) );
            ssn = narrow;
            i += 4;
        }
        else
        {
            return false;
        }

        if ( ssn == 0 || ssn > 0x2000 )
            return false;

        // Window clamped to the module end so a stub in the last page cannot read
        // past the mapped image.
        const std::size_t bytes_left = static_cast< std::size_t >( end - stub );
        const std::size_t limit = bytes_left < 64 ? bytes_left : 64;

        for ( std::size_t k = i; k + 1 < limit; ++k )
        {
            const std::uint8_t byte = p[ k ];

            if ( byte == 0xC3 )
                return false;

            if ( byte == 0x0F && p[ k + 1 ] == 0x05 )
            {
                const std::uint64_t address = stub + k;
                if ( !in_module( address, base, end ) )
                    return false;

                ssn_out = ssn;
                syscall_out = address;
                return true;
            }
        }

        return false;
    }

    // -----------------------------------------------------------------------
    // 2. version_from_path, copied from source/framework/roblox/offsets_verify.cpp
    // -----------------------------------------------------------------------

    constexpr std::string_view version_prefix = "version-";
    constexpr std::size_t version_digits = 16;

    [[nodiscard]] bool is_hex( char c ) noexcept
    {
        return ( c >= '0' && c <= '9' ) || ( c >= 'a' && c <= 'f' ) || ( c >= 'A' && c <= 'F' );
    }

    [[nodiscard]] std::string version_from_path( std::string_view path )
    {
        std::string best;

        std::size_t search_from = 0;
        while ( search_from < path.size( ) )
        {
            const std::size_t at = path.find( version_prefix, search_from );
            if ( at == std::string_view::npos )
                break;

            const std::size_t digits_at = at + version_prefix.size( );
            if ( digits_at + version_digits <= path.size( ) )
            {
                const std::string_view digits = path.substr( digits_at, version_digits );
                bool all_hex = true;
                for ( const char c : digits )
                {
                    if ( !is_hex( c ) )
                    {
                        all_hex = false;
                        break;
                    }
                }

                const std::size_t after = digits_at + version_digits;
                const bool terminated = after >= path.size( ) || path[ after ] == '\\' || path[ after ] == '/';

                if ( all_hex && terminated )
                    best.assign( path.substr( at, version_prefix.size( ) + version_digits ) );
            }

            search_from = at + 1;
        }

        return best;
    }

    int g_failures = 0;

    void expect( bool condition, const char* what )
    {
        if ( condition )
        {
            std::printf( "  ok    %s\n", what );
            return;
        }

        std::printf( "  FAIL  %s\n", what );
        ++g_failures;
    }
}  // namespace

int main( )
{
    std::printf( "decode_ssn\n" );

    // Real bytes from ntdll 10.0.19041.4842.
    // NtReadVirtualMemory, SSN 0x3F, syscall at stub+0x12.
    alignas( 8 ) static const std::uint8_t read_stub[] = {
        0x4C, 0x8B, 0xD1, 0xB8, 0x3F, 0x00, 0x00, 0x00, 0xF6, 0x04, 0x25, 0x08, 0x03, 0xFE, 0x7F, 0x01, 0x75, 0x03, 0x0F, 0x05, 0xC3, 0xCD, 0x2E, 0xC3
    };

    // NtWriteVirtualMemory, SSN 0x3A.
    alignas( 8 ) static const std::uint8_t write_stub[] = {
        0x4C, 0x8B, 0xD1, 0xB8, 0x3A, 0x00, 0x00, 0x00, 0xF6, 0x04, 0x25, 0x08, 0x03, 0xFE, 0x7F, 0x01, 0x75, 0x03, 0x0F, 0x05, 0xC3, 0xCD, 0x2E, 0xC3
    };

    // NtAllocateVirtualMemory, SSN 0x18.
    alignas( 8 ) static const std::uint8_t alloc_stub[] = {
        0x4C, 0x8B, 0xD1, 0xB8, 0x18, 0x00, 0x00, 0x00, 0xF6, 0x04, 0x25, 0x08, 0x03, 0xFE, 0x7F, 0x01, 0x75, 0x03, 0x0F, 0x05, 0xC3, 0xCD, 0x2E, 0xC3
    };

    // The 16-bit mov form, as seen on some builds.
    alignas( 8 ) static const std::uint8_t narrow_stub[] = {
        0x4C, 0x8B, 0xD1, 0x66, 0xB8, 0x55, 0x00, 0xF6, 0x04, 0x25, 0x08, 0x03, 0xFE, 0x7F, 0x01, 0x75, 0x03, 0x0F, 0x05, 0xC3
    };

    // Not a syscall stub: the prologue does not match.
    alignas( 8 ) static const std::uint8_t not_a_stub[] = {
        0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x01, 0x33, 0xC0, 0x89, 0x02, 0xC3
    };

    // A stub whose ret comes before any syscall: decoding must fail rather than
    // scanning into the neighbouring function's bytes.
    alignas( 8 ) static const std::uint8_t ret_first[] = {
        0x4C, 0x8B, 0xD1, 0xB8, 0x20, 0x00, 0x00, 0x00, 0xC3, 0x90, 0x90, 0x90, 0x0F, 0x05, 0xC3
    };

    // SSN out of the accepted range.
    alignas( 8 ) static const std::uint8_t huge_ssn[] = {
        0x4C, 0x8B, 0xD1, 0xB8, 0xFF, 0xFF, 0x00, 0x00, 0x0F, 0x05, 0xC3
    };

    const std::uint64_t base = 0x100000;
    const std::uint64_t end = 0x200000;

    std::uint32_t ssn = 0;
    std::uint64_t instruction = 0;

    {
        const bool ok = decode_ssn( reinterpret_cast< std::uint64_t >( read_stub ), base, end, ssn, instruction );
        expect( ok, "NtReadVirtualMemory stub decodes" );
        expect( ssn == 0x3F, "NtReadVirtualMemory SSN is 0x3F" );
        expect( instruction == reinterpret_cast< std::uint64_t >( read_stub ) + 0x12, "syscall found at stub+0x12" );
    }

    {
        const bool ok = decode_ssn( reinterpret_cast< std::uint64_t >( write_stub ), base, end, ssn, instruction );
        expect( ok && ssn == 0x3A, "NtWriteVirtualMemory SSN is 0x3A" );
    }

    {
        const bool ok = decode_ssn( reinterpret_cast< std::uint64_t >( alloc_stub ), base, end, ssn, instruction );
        expect( ok && ssn == 0x18, "NtAllocateVirtualMemory SSN is 0x18" );
    }

    {
        const bool ok = decode_ssn( reinterpret_cast< std::uint64_t >( narrow_stub ), base, end, ssn, instruction );
        expect( ok && ssn == 0x55, "16-bit mov form decodes" );
    }

    {
        const bool ok = decode_ssn( reinterpret_cast< std::uint64_t >( not_a_stub ), base, end, ssn, instruction );
        expect( !ok, "non-stub prologue is rejected" );
    }

    {
        const bool ok = decode_ssn( reinterpret_cast< std::uint64_t >( ret_first ), base, end, ssn, instruction );
        expect( !ok, "ret before syscall is rejected" );
    }

    {
        const bool ok = decode_ssn( reinterpret_cast< std::uint64_t >( huge_ssn ), base, end, ssn, instruction );
        expect( !ok, "out-of-range SSN is rejected" );
    }

    {
        // A stub whose syscall instruction would fall past the declared module
        // end. The real address is the buffer below; module_end is chosen so the
        // scan window is clamped before the trailing bytes are reached.
        alignas( 8 ) static std::uint8_t tail[ 24 ];
        std::memcpy( tail, read_stub, sizeof( read_stub ) );

        const std::uint64_t stub_address = reinterpret_cast< std::uint64_t >( tail );
        const std::uint64_t clamped_end = stub_address + 8;  // window ends inside the mov

        const bool ok = decode_ssn( stub_address, stub_address, clamped_end, ssn, instruction );
        expect( !ok, "scan window is clamped to the module end" );
    }

    std::printf( "\nversion_from_path\n" );

    const std::string real_path =
        "C:\\Users\\tester\\AppData\\Local\\Roblox\\Versions\\version-5cf2272675e145f5\\RobloxPlayerBeta.exe";

    expect( version_from_path( real_path ) == "version-5cf2272675e145f5", "real install path" );

    const std::string second =
        "C:\\Users\\tester\\AppData\\Local\\Roblox\\Versions\\version-a6be0dc9d0dd480e\\RobloxPlayerBeta.exe";

    expect( version_from_path( second ) == "version-a6be0dc9d0dd480e", "second install path" );

    expect( version_from_path( "" ).empty( ), "empty path yields empty" );
    expect( version_from_path( "C:\\Roblox\\Player.exe" ).empty( ), "path without a version yields empty" );

    expect(
        version_from_path( "C:\\version-notahexstring\\RobloxPlayerBeta.exe" ).empty( ),
        "non-hex digits are rejected" );

    expect(
        version_from_path( "C:\\version-5cf2272675e145f5X\\RobloxPlayerBeta.exe" ).empty( ),
        "unterminated 16-digit run is rejected" );

    // A profile folder that happens to contain the token must not win over the
    // real version folder that follows it.
    const std::string decoy =
        "C:\\version-aaaaaaaaaaaaaaaa\\Roblox\\Versions\\version-5cf2272675e145f5\\RobloxPlayerBeta.exe";

    expect( version_from_path( decoy ) == "version-5cf2272675e145f5", "last valid occurrence wins" );

    std::printf( "\n%s\n", g_failures == 0 ? "all checks passed" : "FAILURES PRESENT" );
    return g_failures == 0 ? 0 : 1;
}
