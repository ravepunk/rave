// Decodes the ServerIP field and looks for the network client.
//
// Context: a first probe found DataModel+0x5a0 (the table's ServerIP) holding a
// pointer, not a string descriptor, and PlaceVersion reading a sane 1232. No
// latency field appeared in the DataModel or Workspace, and no region string
// appeared among the DataModel's children.
//
// This tool answers two questions:
//
//   1. What is at DataModel+0x5a0? If it decodes to an IPv4 address, the region
//      can be resolved from it. The scan walks the pointed-to struct looking for
//      a four-byte sequence whose octets are all plausible, and for a u32 whose
//      byte order reads as a routable address.
//
//   2. Where is the network client? Roblox keeps replicated instances and the
//      ping under a NetworkClient or similar object, usually reachable from the
//      DataModel's service list. The scan walks every service, then every child
//      of every service two levels deep, looking for names and classes that
//      mention network, ping, latency, server or region, and reports the offsets
//      where a latency-shaped number lives.
//
// Build:
//   cl /nologo /std:c++20 /EHsc /O2 /Fe:tools\network_probe.exe tools\network_probe.cpp
//
// Run, with a game loaded:
//   tools\network_probe.exe

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <TlHelp32.h>

#include <cctype>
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
    constexpr std::uint64_t DataModelServerIp = 0x5a0;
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

    [[nodiscard]] std::string read_string_descriptor( std::uint64_t descriptor )
    {
        std::uint64_t length = 0, capacity = 0, pointer = 0;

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

        return read_string_descriptor( container );
    }

    [[nodiscard]] std::string instance_class( std::uint64_t object )
    {
        std::uint64_t descriptor = 0;
        if ( !read_value( object + off::InstanceClassDescriptor, descriptor ) || !descriptor )
            return {};

        std::uint64_t name = 0;
        if ( !read_value( descriptor + 0x8, name ) || !name )
            return {};

        return read_string_descriptor( name );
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
        if ( count == 0 || count > 8000 )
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

    [[nodiscard]] std::string lowercase( std::string text )
    {
        for ( char& c : text )
            c = static_cast< char >( std::tolower( static_cast< unsigned char >( c ) ) );

        return text;
    }

    // True when a 32-bit value reads as a routable IPv4 address in network byte
    // order: neither octet zero nor 255, and not in a private or loopback range
    // that a game server would never use.
    [[nodiscard]] bool looks_like_ipv4( std::uint32_t value, char* text, std::size_t capacity )
    {
        const unsigned int a = ( value >> 24 ) & 0xFF;
        const unsigned int b = ( value >> 16 ) & 0xFF;
        const unsigned int c = ( value >> 8 ) & 0xFF;
        const unsigned int d = value & 0xFF;

        if ( a == 0 || a == 127 || a >= 224 )
            return false;

        if ( b == 0 && c == 0 && d == 0 )
            return false;

        std::snprintf( text, capacity, "%u.%u.%u.%u", a, b, c, d );
        return true;
    }

    // A candidate is described by where it lives relative to some object.
    struct candidate_t
    {
        std::string where;
        std::uint64_t offset = 0;
        std::string kind;
        std::string value;
    };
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

    std::uint64_t engine = 0, fake = 0, datamodel = 0;
    read_value( base + off::VisualEnginePointer, engine );
    read_value( engine + off::VisualEngineFakeDataModel, fake );
    read_value( fake + off::RealDataModel, datamodel );

    std::printf( "datamodel 0x%llX\n\n", static_cast< unsigned long long >( datamodel ) );

    // --- 1. decode the ServerIP field --------------------------------------

    std::printf( "=== ServerIP field (DataModel+0x%llX) ===\n", static_cast< unsigned long long >( off::DataModelServerIp ) );

    std::uint64_t server_field = 0;
    read_value( datamodel + off::DataModelServerIp, server_field );
    std::printf( "value: 0x%llX\n", static_cast< unsigned long long >( server_field ) );

    if ( server_field > 0x10000 )
    {
        // Walk the pointed-to region looking for an IPv4-shaped word, and for a
        // length-prefixed string that looks like an address or a hostname.
        std::vector< std::uint8_t > buffer( 0x400 );
        if ( read( server_field, buffer.data( ), buffer.size( ) ) )
        {
            char text[ 32 ];

            for ( std::size_t offset = 0; offset + 4 <= buffer.size( ); offset += 4 )
            {
                std::uint32_t value = 0;
                std::memcpy( &value, buffer.data( ) + offset, 4 );

                if ( looks_like_ipv4( value, text, sizeof( text ) ) )
                    std::printf( "  +0x%03zX  ipv4 (big endian) %s\n", offset, text );

                // The same bytes read little-endian, in case the field is stored
                // the other way round.
                const std::uint32_t swapped = ( ( value & 0xFF ) << 24 ) | ( ( value & 0xFF00 ) << 8 ) |
                                              ( ( value >> 8 ) & 0xFF00 ) | ( ( value >> 24 ) & 0xFF );

                if ( swapped != value && looks_like_ipv4( swapped, text, sizeof( text ) ) )
                    std::printf( "  +0x%03zX  ipv4 (little endian) %s\n", offset, text );
            }

            // Printable runs inside the struct: a hostname or a region string.
            std::string run;

            for ( std::size_t i = 0; i < buffer.size( ); ++i )
            {
                const unsigned char c = buffer[ i ];

                if ( c >= 0x20 && c <= 0x7e )
                {
                    run.push_back( static_cast< char >( c ) );
                }
                else
                {
                    if ( run.size( ) >= 4 )
                        std::printf( "  +0x%03zX  text '%s'\n", i - run.size( ), run.c_str( ) );

                    run.clear( );
                }
            }
        }
        else
        {
            std::printf( "  the pointed-to region is not readable\n" );
        }
    }

    std::printf( "\n" );

    // --- 2. find network-ish services --------------------------------------

    std::printf( "=== services and children mentioning network, ping, server or region ===\n" );

    const auto services = children( datamodel );

    std::vector< std::uint64_t > interesting;

    const char* keywords[] = { "network", "ping", "latency", "server", "region", "replicat", "cluster", "matchmak" };

    for ( const std::uint64_t service : services )
    {
        const std::string name = instance_name( service );
        const std::string class_name = instance_class( service );

        const std::string haystack = lowercase( name + " " + class_name );

        for ( const char* keyword : keywords )
        {
            if ( haystack.find( keyword ) != std::string::npos )
            {
                std::printf( "  service 0x%llX  name '%s'  class '%s'\n",
                             static_cast< unsigned long long >( service ),
                             name.c_str( ),
                             class_name.c_str( ) );

                interesting.push_back( service );
                break;
            }
        }
    }

    if ( interesting.empty( ) )
        std::printf( "  none at the service level\n" );

    std::printf( "\n" );

    // One level deeper: a network client is usually a child of one of these.
    std::printf( "=== children of those services ===\n" );

    int deeper = 0;

    for ( const std::uint64_t service : interesting )
    {
        for ( const std::uint64_t child : children( service ) )
        {
            const std::string name = instance_name( child );
            const std::string class_name = instance_class( child );

            if ( name.empty( ) && class_name.empty( ) )
                continue;

            std::printf( "  0x%llX  name '%s'  class '%s'\n",
                         static_cast< unsigned long long >( child ),
                         name.c_str( ),
                         class_name.c_str( ) );

            ++deeper;

            if ( deeper > 40 )
                break;
        }
    }

    if ( deeper == 0 )
        std::printf( "  none\n" );

    std::printf( "\n" );

    // --- 3. latency-shaped values in the interesting services --------------

    std::printf( "=== latency-shaped numbers in those services (sampled twice) ===\n" );

    // Only the services matched above are scanned, and only for values in a
    // plausible round-trip range. The sample is repeated to separate a live
    // value from a constant.
    const auto scan = []( const std::vector< std::uint64_t >& objects, bool report )
    {
        int found = 0;

        for ( const std::uint64_t object : objects )
        {
            std::vector< std::uint8_t > buffer( 0x400 );
            if ( !read( object, buffer.data( ), buffer.size( ) ) )
                continue;

            for ( std::size_t offset = 0; offset + 4 <= buffer.size( ); offset += 4 )
            {
                float as_float = 0.0f;
                std::memcpy( &as_float, buffer.data( ) + offset, 4 );

                std::int32_t as_int = 0;
                std::memcpy( &as_int, buffer.data( ) + offset, 4 );

                const bool float_ok = std::isfinite( as_float ) && as_float >= 2.0f && as_float <= 1000.0f;
                const bool int_ok = as_int >= 2 && as_int <= 1000;

                if ( !float_ok && !int_ok )
                    continue;

                if ( report )
                {
                    std::printf( "  0x%llX +0x%03zX  %s %g\n",
                                 static_cast< unsigned long long >( object ),
                                 offset,
                                 float_ok ? "float" : "int  ",
                                 float_ok ? static_cast< double >( as_float ) : static_cast< double >( as_int ) );
                }

                ++found;

                if ( found > 60 )
                    return;
            }
        }

        if ( report && found == 0 )
            std::printf( "  no candidate\n" );
    };

    std::printf( "first sample:\n" );
    scan( interesting, true );

    std::printf( "\nwaiting 4 seconds...\n" );
    Sleep( 4000 );

    std::printf( "second sample:\n" );
    scan( interesting, true );

    std::printf( "\n" );
    std::printf( "a value that differs between samples is live; one that repeats is a constant.\n" );

    CloseHandle( g_process );
    return 0;
}
