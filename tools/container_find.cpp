// Finds the container that actually holds the world's collision geometry.
//
// The previous answer, Workspace+0x348, no longer holds primitives. Measured now:
// 8192 slots, eight readable entries, all with position (0.5, 0.0, 0.0) and size
// (0.00, 0.00, 0.00), and the primitive of a known bone is not among them. Whatever
// it is, it is not the geometry set.
//
// The mistake in the earlier measurement was validating the container in isolation
// -- the entries looked like primitives, so the container was assumed to be the
// primitive set. What was missing is a link to something known independently.
//
// This probe uses that link. It takes a bone's primitive, obtained through
// Player -> Character -> Part -> Primitive, which is the path the live ESP uses and
// which is known to work. Then it walks every container reachable from the
// Workspace and the World and reports which ones contain that address. A container
// that holds a known primitive is the primitive set; a container that merely looks
// like one is not.
//
// It also reports the shape of each candidate, so the offset that survives this can
// be used directly.
//
// Build:
//   cl /nologo /std:c++20 /EHsc /O2 /Fe:tools\container_find.exe tools\container_find.cpp
//
// Run, with a game loaded:
//   tools\container_find.exe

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
    constexpr std::uint64_t WorkspaceWorld = 0x750;
    constexpr std::uint64_t PlayersLocalPlayer = 0x118;
    constexpr std::uint64_t PlayerCharacter = 0x2c0;
    constexpr std::uint64_t PartPrimitive = 0x178;

    constexpr std::uint64_t InstanceChildrenStart = 0x70;
    constexpr std::uint64_t InstanceNameContainer = 0x68;
    constexpr std::uint64_t InstanceClassDescriptor = 0x18;

    constexpr std::uint64_t PrimitivePosition = 0xd4;
    constexpr std::uint64_t PrimitiveSize = 0x1c4;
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

    std::uint64_t engine = 0, fake = 0, datamodel = 0, workspace = 0, world = 0;
    read_value( base + off::VisualEnginePointer, engine );
    read_value( engine + off::VisualEngineFakeDataModel, fake );
    read_value( fake + off::RealDataModel, datamodel );
    read_value( datamodel + off::DataModelWorkspace, workspace );
    read_value( workspace + off::WorkspaceWorld, world );

    // --- a primitive whose address is known to be right --------------------

    std::uint64_t players = 0;
    for ( const std::uint64_t child : children( datamodel ) )
    {
        if ( instance_class( child ) == "Players" )
        {
            players = child;
            break;
        }
    }

    std::uint64_t local = 0;
    read_value( players + off::PlayersLocalPlayer, local );

    std::uint64_t character = 0;
    read_value( local + off::PlayerCharacter, character );

    // Several known primitives, not just one: a container might hold some parts and
    // not others, and a single address could be missed for an unrelated reason.
    std::vector< std::uint64_t > known;

    for ( const std::uint64_t part : children( character ) )
    {
        std::uint64_t primitive = 0;
        if ( !read_value( part + off::PartPrimitive, primitive ) || !primitive )
            continue;

        float position[ 3 ]{};
        float size[ 3 ]{};

        if ( !read( primitive + off::PrimitivePosition, position, sizeof( position ) ) ||
             !read( primitive + off::PrimitiveSize, size, sizeof( size ) ) )
            continue;

        // Only parts with real geometry. Attachments such as Health and Animate
        // report zero size and are not in the collision set.
        if ( size[ 0 ] <= 0.0f && size[ 1 ] <= 0.0f && size[ 2 ] <= 0.0f )
            continue;

        known.push_back( primitive );
    }

    std::printf( "datamodel 0x%llX\n", static_cast< unsigned long long >( datamodel ) );
    std::printf( "workspace 0x%llX\n", static_cast< unsigned long long >( workspace ) );
    std::printf( "world     0x%llX\n", static_cast< unsigned long long >( world ) );
    std::printf( "known primitives: %zu\n\n", known.size( ) );

    if ( known.empty( ) )
    {
        std::printf( "no part primitives found; is a character spawned?\n" );
        return 1;
    }

    // --- candidates --------------------------------------------------------

    struct hit_t
    {
        std::string where;
        std::uint64_t container = 0;
        int found = 0;
        std::size_t non_null = 0;
        std::size_t real = 0;
    };

    std::vector< hit_t > hits;

    const auto examine = [ & ]( const char* label, std::uint64_t owner, std::uint64_t offset )
    {
        std::uint64_t container = 0;
        if ( !read_value( owner + offset, container ) || !container || container < 0x10000 )
            return;

        std::vector< std::uint64_t > slots( 8192 );
        if ( !read( container, slots.data( ), slots.size( ) * sizeof( std::uint64_t ) ) )
            return;

        hit_t hit{};
        hit.where = std::string( label ) + "+0x" + std::to_string( offset );
        hit.container = container;

        std::vector< std::uint8_t > block( 288 );

        for ( const std::uint64_t address : slots )
        {
            if ( !address || address < 0x10000 )
                continue;

            ++hit.non_null;

            for ( const std::uint64_t candidate : known )
            {
                if ( candidate == address )
                    ++hit.found;
            }

            if ( !read( address + 0xb0, block.data( ), block.size( ) ) )
                continue;

            float size[ 3 ]{};
            std::memcpy( size, block.data( ) + ( off::PrimitiveSize - 0xb0 ), sizeof( size ) );

            // A real primitive has non-degenerate geometry. This is the check the
            // earlier measurement lacked: it says the entry looks like a primitive,
            // and the known-address test says the container is the right one.
            if ( size[ 0 ] > 0.05f || size[ 1 ] > 0.05f || size[ 2 ] > 0.05f )
                ++hit.real;
        }

        if ( hit.found > 0 )
            hits.push_back( hit );
    };

    // Every eight-byte field of the Workspace and the World is a candidate. The
    // geometry hangs off one of the two, and the earlier offset was found by this
    // same walk, so the range is known to contain it.
    for ( std::uint64_t offset = 0x0; offset < 0x1000; offset += 8 )
        examine( "Workspace", workspace, offset );

    for ( std::uint64_t offset = 0x0; offset < 0x1000; offset += 8 )
        examine( "World", world, offset );

    std::printf( "=== containers holding a known primitive ===\n\n" );

    if ( hits.empty( ) )
    {
        std::printf( "  none. The geometry is not in a flat container reachable from\n" );
        std::printf( "  Workspace or World by a direct pointer at these offsets.\n" );
    }

    for ( const hit_t& hit : hits )
    {
        std::printf( "  %-20s -> 0x%llX   known %d/%zu   non-null %zu   real-size %zu\n",
                     hit.where.c_str( ),
                     static_cast< unsigned long long >( hit.container ),
                     hit.found,
                     known.size( ),
                     hit.non_null,
                     hit.real );
    }

    std::printf( "\n" );
    std::printf( "The right container holds every known primitive and has many entries\n" );
    std::printf( "with real size. A container holding one or two is a coincidence.\n" );

    CloseHandle( g_process );
    return 0;
}
