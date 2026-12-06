// Locates the client's own latency and server region fields.
//
// The status bar needs a round-trip time and a server location. Both are things
// the client already knows: it displays the ping in its own performance stats and
// the region in its server list. What is not known is where either lives.
//
// This probes for them:
//
//   1. Ping. Roblox stores the rolling round-trip time as a float or an int in
//      milliseconds, somewhere reachable from the DataModel or the network
//      client. A plausible value is between 1 and 2000. Scanning for a lone
//      in-range number would produce thousands of hits, so the scan is
//      restricted to structures the client is known to reach and the result is
//      sampled twice, seconds apart, to confirm the value moves the way latency
//      does.
//
//   2. Region. The DataModel exposes ServerIP; recent clients also carry a
//      country or region string near the server fields. Strings are easier to
//      confirm than numbers, because a country name or a city name is
//      recognisable on sight.
//
// Build:
//   cl /nologo /std:c++20 /EHsc /O2 /Fe:tools\server_probe.exe tools\server_probe.cpp
//
// Run, with a game loaded:
//   tools\server_probe.exe

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <TlHelp32.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace off
{
    constexpr std::uint64_t VisualEnginePointer = 0x8a07518;
    constexpr std::uint64_t VisualEngineFakeDataModel = 0xaf0;
    constexpr std::uint64_t RealDataModel = 0x1f8;
    constexpr std::uint64_t DataModelWorkspace = 0x168;
    constexpr std::uint64_t DataModelServerIp = 0x5a0;
    constexpr std::uint64_t DataModelJobId = 0x108;
    constexpr std::uint64_t DataModelPlaceVersion = 0x1bc;
    constexpr std::uint64_t InstanceChildrenStart = 0x70;
    constexpr std::uint64_t InstanceNameContainer = 0x68;
    constexpr std::uint64_t InstanceClassDescriptor = 0x18;
}

namespace
{
    HANDLE g_process = nullptr;

    [[nodiscard]] bool read( std::uint64_t address, void* buffer, std::size_t size )
    {
        SIZE_T got = 0;
        return ReadProcessMemory( g_process, reinterpret_cast< LPCVOID >( static_cast< std::uintptr_t >( address ) ), buffer, size, &got ) &&
               got == size;
    }

    template< typename T >
    [[nodiscard]] bool read_value( std::uint64_t address, T& out )
    {
        return read( address, &out, sizeof( T ) );
    }

    [[nodiscard]] std::uint64_t module_base( DWORD pid )
    {
        HANDLE snapshot = CreateToolhelp32Snapshot( TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid );
        if ( snapshot == INVALID_HANDLE_VALUE )
            return 0;

        MODULEENTRY32 entry{};
        entry.dwSize = sizeof( entry );

        std::uint64_t base = 0;
        if ( Module32First( snapshot, &entry ) )
            base = reinterpret_cast< std::uint64_t >( entry.modBaseAddr );

        CloseHandle( snapshot );
        return base;
    }

    [[nodiscard]] std::string read_string_at( std::uint64_t descriptor )
    {
        std::uint64_t length = 0;
        std::uint64_t capacity = 0;
        std::uint64_t pointer = 0;

        if ( !read_value( descriptor + 0x10, length ) || !read_value( descriptor + 0x18, capacity ) ||
             !read_value( descriptor, pointer ) )
            return {};

        if ( length == 0 || length > 400 || capacity < length )
            return {};

        std::string result( length, '\0' );

        if ( length < 16 )
        {
            if ( !read( descriptor, result.data( ), length ) )
                return {};
        }
        else
        {
            if ( pointer < 0x10000 || !read( pointer, result.data( ), length ) )
                return {};
        }

        for ( const char c : result )
        {
            const unsigned char u = static_cast< unsigned char >( c );
            if ( u < 0x20 || u > 0x7e )
                return {};
        }

        return result;
    }

    [[nodiscard]] std::string instance_name( std::uint64_t object )
    {
        std::uint64_t container = 0;
        if ( !read_value( object + off::InstanceNameContainer, container ) || !container )
            return {};

        return read_string_at( container );
    }

    [[nodiscard]] std::string instance_class( std::uint64_t object )
    {
        std::uint64_t descriptor = 0;
        if ( !read_value( object + off::InstanceClassDescriptor, descriptor ) || !descriptor )
            return {};

        std::uint64_t name = 0;
        if ( !read_value( descriptor + 0x8, name ) || !name )
            return {};

        return read_string_at( name );
    }

    [[nodiscard]] std::vector< std::uint64_t > children( std::uint64_t object )
    {
        std::vector< std::uint64_t > result;

        std::uint64_t container = 0;
        if ( !read_value( object + off::InstanceChildrenStart, container ) || !container )
            return result;

        std::uint64_t first = 0, last = 0, end = 0;
        if ( !read_value( container, first ) || !read_value( container + 8, last ) || !read_value( container + 16, end ) )
            return result;

        if ( !first || last <= first )
            return result;

        const std::size_t count = static_cast< std::size_t >( ( last - first ) / 16 );
        if ( count == 0 || count > 5000 )
            return result;

        std::vector< std::uint8_t > buffer( count * 16 );
        if ( !read( first, buffer.data( ), buffer.size( ) ) )
            return result;

        for ( std::size_t i = 0; i < count; ++i )
        {
            std::uint64_t value = 0;
            std::memcpy( &value, buffer.data( ) + i * 16, 8 );

            if ( value )
                result.push_back( value );
        }

        return result;
    }

    // Scans a window of 8-byte words for a float in a plausible latency range.
    // Reports every hit with its offset so the caller can look for one that
    // changes between samples.
    void scan_for_latency( const char* label, std::uint64_t base, std::size_t bytes, float minimum, float maximum )
    {
        std::vector< std::uint8_t > buffer( bytes );
        if ( !read( base, buffer.data( ), buffer.size( ) ) )
        {
            std::printf( "  %s: not readable\n", label );
            return;
        }

        int printed = 0;

        for ( std::size_t offset = 0; offset + 8 <= buffer.size( ); offset += 8 )
        {
            float as_float = 0.0f;
            std::memcpy( &as_float, buffer.data( ) + offset, 4 );

            if ( std::isfinite( as_float ) && as_float >= minimum && as_float <= maximum )
            {
                if ( printed < 12 )
                {
                    std::printf( "  %s +0x%03zX  float %.1f\n", label, offset, as_float );
                    ++printed;
                }
            }

            std::int32_t as_int = 0;
            std::memcpy( &as_int, buffer.data( ) + offset, 4 );

            if ( as_int >= static_cast< std::int32_t >( minimum ) && as_int <= static_cast< std::int32_t >( maximum ) )
            {
                if ( printed < 12 )
                {
                    std::printf( "  %s +0x%03zX  int   %d\n", label, offset, as_int );
                    ++printed;
                }
            }
        }

        if ( printed == 0 )
            std::printf( "  %s: no candidate in range\n", label );
    }
}  // namespace

int main( )
{
    DWORD pid = 0;
    HANDLE snapshot = CreateToolhelp32Snapshot( TH32CS_SNAPPROCESS, 0 );
    PROCESSENTRY32 entry{};
    entry.dwSize = sizeof( entry );

    if ( Process32First( snapshot, &entry ) )
    {
        do
        {
            if ( _stricmp( entry.szExeFile, "RobloxPlayerBeta.exe" ) == 0 )
            {
                pid = entry.th32ProcessID;
                break;
            }
        } while ( Process32Next( snapshot, &entry ) );
    }

    CloseHandle( snapshot );

    if ( !pid )
    {
        std::printf( "RobloxPlayerBeta.exe not running\n" );
        return 1;
    }

    g_process = OpenProcess( PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, FALSE, pid );
    if ( !g_process )
    {
        std::printf( "OpenProcess failed: %lu  (run as administrator)\n", GetLastError( ) );
        return 1;
    }

    const std::uint64_t base = module_base( pid );

    std::uint64_t engine = 0, fake = 0, datamodel = 0, workspace = 0;
    read_value( base + off::VisualEnginePointer, engine );
    read_value( engine + off::VisualEngineFakeDataModel, fake );
    read_value( fake + off::RealDataModel, datamodel );
    read_value( datamodel + off::DataModelWorkspace, workspace );

    std::printf( "pid %lu\n", pid );
    std::printf( "datamodel  0x%llX\n", static_cast< unsigned long long >( datamodel ) );
    std::printf( "workspace  0x%llX\n\n", static_cast< unsigned long long >( workspace ) );

    // --- what the DataModel already exposes --------------------------------

    std::printf( "--- DataModel server fields ---\n" );

    std::printf( "job id        : '%s'\n", instance_name( datamodel ).c_str( ) );

    std::uint64_t job = 0;
    if ( read_value( datamodel + off::DataModelJobId, job ) && job )
        std::printf( "JobId field   : 0x%llX\n", static_cast< unsigned long long >( job ) );

    std::uint64_t server_ip = 0;
    if ( read_value( datamodel + off::DataModelServerIp, server_ip ) )
        std::printf( "ServerIP      : 0x%llX\n", static_cast< unsigned long long >( server_ip ) );

    std::uint32_t place_version = 0;
    if ( read_value( datamodel + off::DataModelPlaceVersion, place_version ) )
        std::printf( "PlaceVersion  : %u\n", place_version );

    std::printf( "\n" );

    // The ServerIP field holds a pointer or an inline string depending on build.
    // Reading it as a string descriptor is the cheap test.
    if ( server_ip > 0x10000 )
    {
        const std::string as_string = read_string_at( server_ip );
        if ( !as_string.empty( ) )
            std::printf( "ServerIP reads as string: '%s'\n\n", as_string.c_str( ) );
        else
            std::printf( "ServerIP is not a string descriptor; it is likely a struct or an id\n\n" );
    }

    // --- look for region names ---------------------------------------------

    // Country and city names appear as plain strings. Walking the DataModel's
    // children is cheap and a match is unambiguous.
    std::printf( "--- scanning for region-like strings ---\n" );

    const auto children_of = children( datamodel );

    int region_hits = 0;

    for ( const std::uint64_t child : children_of )
    {
        const std::string class_name = instance_class( child );
        const std::string name = instance_name( child );

        if ( class_name.empty( ) && name.empty( ) )
            continue;

        // A region name is short and alphabetic. Filtering to that keeps the
        // output readable.
        const auto looks_like_region = []( const std::string& text ) -> bool
        {
            if ( text.size( ) < 3 || text.size( ) > 32 )
                return false;

            for ( const char c : text )
            {
                if ( !std::isalpha( static_cast< unsigned char >( c ) ) && c != ' ' && c != '-' && c != ',' )
                    return false;
            }

            return true;
        };

        if ( looks_like_region( name ) && name != "Workspace" && name != "Players" && name != "Lighting" && name != "ReplicatedStorage" &&
             name != "ServerScriptService" && name != "ServerStorage" && name != "StarterGui" && name != "StarterPack" &&
             name != "StarterPlayer" && name != "SoundService" && name != "Chat" && name != "Teams" && name != "TestService" )
        {
            std::printf( "  name  '%s'  (class '%s')\n", name.c_str( ), class_name.c_str( ) );
            ++region_hits;
        }
    }

    if ( region_hits == 0 )
        std::printf( "  none at the DataModel level; region is probably on the network client\n" );

    std::printf( "\n" );

    // --- look for latency --------------------------------------------------

    // The scan is run twice, five seconds apart. A latency value drifts; a
    // constant in range does not. Comparing the two samples is what separates a
    // real field from a coincidence.
    std::printf( "--- latency candidates (sampled twice, 5 s apart) ---\n" );
    std::printf( "first sample:\n" );

    scan_for_latency( "datamodel", datamodel, 0x800, 1.0f, 2000.0f );
    scan_for_latency( "workspace", workspace, 0x200, 1.0f, 2000.0f );

    std::printf( "\nwaiting 5 seconds for the second sample...\n" );
    Sleep( 5000 );

    std::printf( "second sample:\n" );
    scan_for_latency( "datamodel", datamodel, 0x800, 1.0f, 2000.0f );
    scan_for_latency( "workspace", workspace, 0x200, 1.0f, 2000.0f );

    std::printf( "\n" );
    std::printf( "a candidate whose value differs between the two samples is latency.\n" );
    std::printf( "a candidate identical in both is a constant and is not.\n" );

    CloseHandle( g_process );
    return 0;
}
