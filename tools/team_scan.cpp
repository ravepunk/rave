// Locates where the client keeps team information.
//
// A previous probe scanned the Player object for a pointer whose class resolves
// to "Team" and found nothing, and the Players service held no Team instance. On
// a free-for-all server that is expected. This probe is meant to run on a server
// that HAS teams, and it approaches the question from several angles so that one
// of them lands:
//
//   1. The Players service. A server with teams holds Team instances as its
//      children. If they are there, the whole team list is one walk away and the
//      player's team can be resolved by finding which Team owns them -- either
//      through a member on the Player, or by comparing the Team's own player list.
//
//   2. The Team instances themselves. A Team holds PlayerTeamColor or TeamColor
//      and a list of members. Reported in full so the shape is visible.
//
//   3. String search. The team name, once known from the scoreboard, appears in
//      memory as a StringValue. Searching for it finds the holder and therefore
//      the offset chain.
//
//   4. The character's painted colour. Team assignment usually paints the
//      character, so the BodyColors instance under the character is reported with
//      every colour field it holds.
//
// Build:
//   cl /nologo /std:c++20 /EHsc /O2 /Fe:tools\team_scan.exe tools\team_scan.cpp
//
// Run, with a game loaded and the player on a team:
//   tools\team_scan.exe
//   tools\team_scan.exe <team-name>      also searches memory for that string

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
    constexpr std::uint64_t PlayersLocalPlayer = 0x118;
    constexpr std::uint64_t PlayerCharacter = 0x2c0;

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

        if ( length == 0 || length > 200 || capacity < length )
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

    [[nodiscard]] std::string lowercase( std::string text )
    {
        for ( char& c : text )
            c = static_cast< char >( std::tolower( static_cast< unsigned char >( c ) ) );

        return text;
    }

    // Walks the target's committed regions looking for a byte pattern. Used to
    // find the team name, whose address then leads back to its holder.
    //
    // The scan is bounded and readable-regions-only: an unbounded walk of a
    // multi-gigabyte process would take minutes and touch unmapped pages.
    void scan_for_string( const std::string& needle, std::vector< std::uint64_t >& hits, std::size_t maximum )
    {
        SYSTEM_INFO info{};
        GetSystemInfo( &info );

        std::uint64_t address = reinterpret_cast< std::uint64_t >( info.lpMinimumApplicationAddress );
        const std::uint64_t ceiling = reinterpret_cast< std::uint64_t >( info.lpMaximumApplicationAddress );

        std::vector< std::uint8_t > buffer;

        while ( address < ceiling && hits.size( ) < maximum )
        {
            MEMORY_BASIC_INFORMATION region{};

            if ( VirtualQueryEx( g_process,
                                 reinterpret_cast< LPCVOID >( static_cast< std::uintptr_t >( address ) ),
                                 &region,
                                 sizeof( region ) ) != sizeof( region ) )
                break;

            const std::uint64_t base = reinterpret_cast< std::uint64_t >( region.BaseAddress );
            const std::uint64_t size = region.RegionSize;

            const bool scannable = region.State == MEM_COMMIT && ( region.Protect == PAGE_READWRITE || region.Protect == PAGE_READONLY ||
                                                                   region.Protect == PAGE_WRITECOPY || region.Protect == PAGE_EXECUTE_READ ||
                                                                   region.Protect == PAGE_EXECUTE_READWRITE || region.Protect == PAGE_EXECUTE_WRITECOPY );

            if ( scannable && size > 0 && size < 64u * 1024u * 1024u )
            {
                buffer.resize( static_cast< std::size_t >( size ) );

                if ( read( base, buffer.data( ), buffer.size( ) ) )
                {
                    // A terminator after the needle keeps "Red" from matching
                    // inside "RedTeamAlpha" when the intent is the exact name.
                    std::string pattern = needle;
                    pattern.push_back( '\0' );

                    for ( std::size_t i = 0; i + pattern.size( ) <= buffer.size( ); ++i )
                    {
                        if ( std::memcmp( buffer.data( ) + i, pattern.data( ), pattern.size( ) ) != 0 )
                            continue;

                        hits.push_back( base + i );

                        if ( hits.size( ) >= maximum )
                            break;
                    }
                }
            }

            address = base + size;
        }
    }
}  // namespace

int main( int argc, char** argv )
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

    std::uint64_t engine = 0, fake = 0, datamodel = 0, players = 0;
    read_value( base + off::VisualEnginePointer, engine );
    read_value( engine + off::VisualEngineFakeDataModel, fake );
    read_value( fake + off::RealDataModel, datamodel );

    for ( const std::uint64_t child : children( datamodel ) )
    {
        if ( instance_class( child ) == "Players" )
        {
            players = child;
            break;
        }
    }

    if ( !players )
    {
        std::printf( "Players service not found; is a game loaded?\n" );
        return 1;
    }

    std::uint64_t local = 0;
    read_value( players + off::PlayersLocalPlayer, local );

    std::printf( "datamodel 0x%llX\n", static_cast< unsigned long long >( datamodel ) );
    std::printf( "players   0x%llX\n", static_cast< unsigned long long >( players ) );
    std::printf( "local     0x%llX  '%s'\n\n", static_cast< unsigned long long >( local ), instance_name( local ).c_str( ) );

    // --- 1. Team instances under Players ----------------------------------

    std::printf( "=== Team instances under Players ===\n" );

    std::vector< std::uint64_t > teams;

    for ( const std::uint64_t child : children( players ) )
    {
        const std::string class_name = instance_class( child );

        if ( class_name == "Team" )
        {
            teams.push_back( child );
            std::printf( "  0x%llX  name '%s'\n", static_cast< unsigned long long >( child ), instance_name( child ).c_str( ) );
        }
    }

    if ( teams.empty( ) )
        std::printf( "  none. Either the server has no teams, or this client does not\n"
                     "  expose them as children of Players.\n" );

    std::printf( "\n" );

    // --- 2. Team internals ------------------------------------------------

    for ( const std::uint64_t team : teams )
    {
        std::printf( "=== team 0x%llX '%s' ===\n",
                     static_cast< unsigned long long >( team ),
                     instance_name( team ).c_str( ) );

        // Scan the Team object for anything recognisable: a BrickColor id, a
        // colour triple, and pointers to instances.
        for ( std::uint64_t offset = 0x8; offset < 0x300; offset += 4 )
        {
            std::int32_t as_int = 0;
            if ( !read_value( team + offset, as_int ) )
                continue;

            if ( as_int > 0 && as_int < 2000 )
                std::printf( "  +0x%03llX  int %d\n", static_cast< unsigned long long >( offset ), as_int );
        }

        for ( std::uint64_t offset = 0x8; offset < 0x300; offset += 8 )
        {
            std::uint64_t as_pointer = 0;
            if ( !read_value( team + offset, as_pointer ) || !as_pointer || as_pointer < 0x10000 || as_pointer > 0x7FFFFFFFFFFF )
                continue;

            const std::string class_name = instance_class( as_pointer );

            if ( !class_name.empty( ) )
                std::printf( "  +0x%03llX  -> 0x%llX  class '%s'  name '%s'\n",
                             static_cast< unsigned long long >( offset ),
                             static_cast< unsigned long long >( as_pointer ),
                             class_name.c_str( ),
                             instance_name( as_pointer ).c_str( ) );
        }

        std::printf( "\n" );
    }

    // --- 3. players and their character colours ---------------------------

    std::printf( "=== players, with the colour their character is painted ===\n\n" );

    for ( const std::uint64_t player : children( players ) )
    {
        if ( instance_class( player ) != "Player" )
            continue;

        std::uint64_t character = 0;
        read_value( player + off::PlayerCharacter, character );

        std::printf( "  %-24s %s\n",
                     instance_name( player ).c_str( ),
                     player == local ? "[self]" : "      " );

        if ( !character )
        {
            std::printf( "      no character\n" );
            continue;
        }

        for ( const std::uint64_t child : children( character ) )
        {
            const std::string class_name = instance_class( child );

            if ( class_name != "BodyColors" && class_name != "Shirt" && class_name != "Pants" )
                continue;

            std::printf( "      %s '%s'\n", class_name.c_str( ), instance_name( child ).c_str( ) );

            // BrickColor fields are integers in the low hundreds. Colour3 fields
            // are three consecutive floats in 0..1.
            for ( std::uint64_t offset = 0x0; offset < 0x200; offset += 4 )
            {
                std::int32_t as_int = 0;
                if ( !read_value( child + offset, as_int ) )
                    continue;

                if ( as_int > 0 && as_int < 2000 )
                    std::printf( "        +0x%03llX  brickcolour int %d\n", static_cast< unsigned long long >( offset ), as_int );
            }

            for ( std::uint64_t offset = 0x0; offset + 12 <= 0x200; offset += 4 )
            {
                float rgb[ 3 ]{};
                if ( !read( child + offset, rgb, sizeof( rgb ) ) )
                    continue;

                bool plausible = true;
                for ( const float channel : rgb )
                {
                    if ( !std::isfinite( channel ) || channel < 0.0f || channel > 1.0f )
                        plausible = false;
                }

                // Require a visible colour: an all-zero triple is padding.
                if ( !plausible || ( rgb[ 0 ] == 0.0f && rgb[ 1 ] == 0.0f && rgb[ 2 ] == 0.0f ) )
                    continue;

                std::printf( "        +0x%03llX  colour %.3f %.3f %.3f  (#%02X%02X%02X)\n",
                             static_cast< unsigned long long >( offset ),
                             rgb[ 0 ], rgb[ 1 ], rgb[ 2 ],
                             static_cast< int >( rgb[ 0 ] * 255.0f + 0.5f ),
                             static_cast< int >( rgb[ 1 ] * 255.0f + 0.5f ),
                             static_cast< int >( rgb[ 2 ] * 255.0f + 0.5f ) );
            }
        }
    }

    std::printf( "\n" );

    // --- 4. string search -------------------------------------------------

    if ( argc > 1 )
    {
        const std::string needle = argv[ 1 ];
        std::printf( "=== searching memory for '%s' ===\n", needle.c_str( ) );

        std::vector< std::uint64_t > hits;
        scan_for_string( needle, hits, 24 );

        if ( hits.empty( ) )
        {
            std::printf( "  not found as a null-terminated string\n" );
        }
        else
        {
            for ( const std::uint64_t hit : hits )
            {
                std::printf( "  0x%llX\n", static_cast< unsigned long long >( hit ) );

                // A StringValue holds its descriptor as a member. Walking back a
                // short distance finds the enclosing object if this is one.
                for ( std::int64_t back = 0; back <= 0x100; back += 8 )
                {
                    const std::uint64_t candidate = hit - static_cast< std::uint64_t >( back );

                    const std::string class_name = instance_class( candidate );
                    if ( !class_name.empty( ) )
                    {
                        std::printf( "      -0x%02llX is an instance: class '%s' name '%s'\n",
                                     static_cast< unsigned long long >( back ),
                                     class_name.c_str( ),
                                     instance_name( candidate ).c_str( ) );
                    }
                }
            }
        }
    }
    else
    {
        std::printf( "pass a team name as an argument to also search memory for it:\n" );
        std::printf( "  team_scan.exe <team-name>\n" );
    }

    CloseHandle( g_process );
    return 0;
}
