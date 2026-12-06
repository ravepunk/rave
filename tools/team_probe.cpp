// Locates Player.Team, Team.Name and Team.TeamColor.
//
// A team check needs to answer "is this player on my team". The Player object
// carries a Team reference; the Team object carries a name and a colour. None of
// the three offsets is in the generated table, so they are measured here.
//
// The probe works from the local player, whose team is known from the game's own
// scoreboard, and reports every candidate field:
//
//   1. Player.Team -- a pointer to a Team instance, found by walking the player's
//      fields and keeping those that resolve to an object whose ClassName is
//      "Team". That is unambiguous: a false pointer cannot produce a matching
//      class descriptor.
//
//   2. Team.Name and Team.TeamColor -- reported by name once the team is found,
//      so the values can be compared against what the game shows.
//
//   3. Humanoid.Health and Humanoid.MaxHealth -- these are in the table already;
//      the probe confirms they read sane values on a live character.
//
// Build:
//   cl /nologo /std:c++20 /EHsc /O2 /Fe:tools\team_probe.exe tools\team_probe.cpp
//
// Run, with a game loaded:
//   tools\team_probe.exe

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
    constexpr std::uint64_t PlayersLocalPlayer = 0x118;
    constexpr std::uint64_t PlayerCharacter = 0x2c0;

    constexpr std::uint64_t InstanceChildrenStart = 0x70;
    constexpr std::uint64_t InstanceNameContainer = 0x68;
    constexpr std::uint64_t InstanceClassDescriptor = 0x18;

    // From the table. Confirmed here rather than assumed.
    constexpr std::uint64_t HumanoidHealth = 0x18c;
    constexpr std::uint64_t HumanoidMaxHealth = 0x1a0;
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

    std::uint64_t players = 0;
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

    std::printf( "players 0x%llX\n", static_cast< unsigned long long >( players ) );
    std::printf( "local   0x%llX  '%s'\n\n", static_cast< unsigned long long >( local ), instance_name( local ).c_str( ) );

    // --- 1. Player.Team ---------------------------------------------------

    std::printf( "=== Player.Team: scanning the Player object for a Team instance ===\n" );

    std::uint64_t team = 0;
    std::uint64_t team_offset = 0;

    for ( std::uint64_t offset = 0x100; offset < 0x600; offset += 8 )
    {
        std::uint64_t candidate = 0;
        if ( !read_value( local + offset, candidate ) || !candidate || candidate < 0x10000 )
            continue;

        const std::string class_name = instance_class( candidate );

        if ( class_name == "Team" )
        {
            std::printf( "  +0x%03llX -> 0x%llX  class 'Team'\n",
                         static_cast< unsigned long long >( offset ),
                         static_cast< unsigned long long >( candidate ) );

            if ( !team )
            {
                team = candidate;
                team_offset = offset;
            }
        }
    }

    if ( !team )
        std::printf( "  no Team reference found; the player may be on no team\n" );

    std::printf( "\n" );

    // --- 2. team fields ---------------------------------------------------

    if ( team )
    {
        std::printf( "=== team fields (team 0x%llX) ===\n", static_cast< unsigned long long >( team ) );
        std::printf( "  name  : '%s'\n", instance_name( team ).c_str( ) );

        std::printf( "  scanning for TeamColor:\n" );

        for ( std::uint64_t offset = 0x8; offset < 0x300; offset += 4 )
        {
            // BrickColor is stored as an integer id. The range is bounded: Roblox
            // brick colours run to a few hundred.
            std::int32_t as_int = 0;
            if ( !read_value( team + offset, as_int ) )
                continue;

            if ( as_int > 0 && as_int < 2000 )
                std::printf( "    +0x%03llX  int %d\n", static_cast< unsigned long long >( offset ), as_int );
        }

        std::printf( "\n" );
    }

    // --- 3. the other players, with their teams ---------------------------

    std::printf( "=== players and teams ===\n" );

    for ( const std::uint64_t player : children( players ) )
    {
        if ( instance_class( player ) != "Player" )
            continue;

        const std::string name = instance_name( player );
        const bool is_local = player == local;

        std::uint64_t player_team = 0;
        if ( team_offset )
            read_value( player + team_offset, player_team );

        const std::string team_name = player_team ? instance_name( player_team ) : std::string( "(none)" );

        std::uint64_t character = 0;
        read_value( player + off::PlayerCharacter, character );

        std::printf( "  %-24s %s team '%s'  (0x%llX)  character %s\n",
                     name.c_str( ),
                     is_local ? "[self]" : "      ",
                     team_name.c_str( ),
                     static_cast< unsigned long long >( player_team ),
                     character ? "yes" : "no" );
    }

    std::printf( "\n" );

    // --- 4. health --------------------------------------------------------

    std::printf( "=== health (Humanoid+0x%llX / +0x%llX) ===\n",
                 static_cast< unsigned long long >( off::HumanoidHealth ),
                 static_cast< unsigned long long >( off::HumanoidMaxHealth ) );

    for ( const std::uint64_t player : children( players ) )
    {
        if ( instance_class( player ) != "Player" )
            continue;

        std::uint64_t character = 0;
        if ( !read_value( player + off::PlayerCharacter, character ) || !character )
            continue;

        std::uint64_t humanoid = 0;
        for ( const std::uint64_t child : children( character ) )
        {
            if ( instance_class( child ) == "Humanoid" )
            {
                humanoid = child;
                break;
            }
        }

        if ( !humanoid )
            continue;

        float health = 0.0f, max_health = 0.0f;
        if ( !read_value( humanoid + off::HumanoidHealth, health ) || !read_value( humanoid + off::HumanoidMaxHealth, max_health ) )
            continue;

        std::printf( "  %-24s health %6.1f / %6.1f  %s\n",
                     instance_name( player ).c_str( ),
                     health,
                     max_health,
                     health <= 0.0f ? "<== DEAD" : "" );
    }

    CloseHandle( g_process );
    return 0;
}
