// Characterises the containers that hold world geometry.
//
// Established by earlier probing:
//
//   Workspace + 0x348, + 0x350, + 0x358  hold dynamic primitives; a character
//                                        bone primitive was found at slot 1856
//                                        of the first one
//   World     + 0x088                    holds static geometry, 48 valid
//                                        primitives in the first 512 slots
//
// A raycast needs to know, for each container:
//
//   * the real length, so a walk does not stop early or run off the end
//   * whether slots are dense or the array has gaps, because a gap is a null
//     entry that must be skipped rather than treated as the end
//   * how many entries are collidable (the CanCollide flag), since testing a
//     decorative part against a visibility ray is wasted work and can produce
//     false occlusion
//   * whether the three containers overlap, which would mean walking one is
//     enough or that all three must be walked
//
// Build:
//   cl /nologo /std:c++20 /EHsc /O2 /Fe:tools\containers_probe.exe tools\containers_probe.cpp
//
// Run, with a game loaded:
//   tools\containers_probe.exe

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <TlHelp32.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <unordered_set>
#include <vector>

namespace off
{
    constexpr std::uint64_t VisualEnginePointer = 0x8a07518;
    constexpr std::uint64_t VisualEngineFakeDataModel = 0xaf0;
    constexpr std::uint64_t RealDataModel = 0x1f8;
    constexpr std::uint64_t DataModelWorkspace = 0x168;
    constexpr std::uint64_t WorkspaceWorld = 0x750;
    constexpr std::uint64_t WorldStaticGeometry = 0x88;
    constexpr std::uint64_t PrimitiveRotation = 0xb0;
    constexpr std::uint64_t PrimitivePosition = 0xd4;
    constexpr std::uint64_t PrimitiveSize = 0x1c4;
    constexpr std::uint64_t PrimitiveFlags = 0x1be;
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

    // A primitive is considered real when its position and size are finite and
    // its size is non-degenerate. Flags are returned so the caller can separate
    // collidable geometry from decoration.
    [[nodiscard]] bool looks_like_primitive( std::uint64_t address, float position[ 3 ], float size[ 3 ], std::uint8_t& flags )
    {
        if ( address < 0x10000 || address > 0x7FFFFFFFFFFF )
            return false;

        if ( !read( address + off::PrimitivePosition, position, sizeof( float ) * 3 ) )
            return false;

        if ( !read( address + off::PrimitiveSize, size, sizeof( float ) * 3 ) )
            return false;

        for ( int i = 0; i < 3; ++i )
        {
            if ( !std::isfinite( position[ i ] ) || std::fabs( position[ i ] ) > 100000.0f )
                return false;

            if ( !std::isfinite( size[ i ] ) || size[ i ] <= 0.0f || size[ i ] > 10000.0f )
                return false;
        }

        // The flag byte is optional: a primitive without it is still geometry,
        // it just cannot be classified as collidable.
        (void)read( address + off::PrimitiveFlags, &flags, sizeof( flags ) );
        return true;
    }

    struct stats_t
    {
        std::uint64_t container = 0;
        std::size_t scanned = 0;
        std::size_t non_null = 0;
        std::size_t valid = 0;
        std::size_t collidable = 0;
        std::size_t first_gap = 0;       // index of the first null after data started
        std::size_t last_valid = 0;
        std::size_t distinct = 0;
    };

    [[nodiscard]] stats_t analyse( const char* label, std::uint64_t container, std::size_t slots )
    {
        stats_t stats{};
        stats.container = container;

        std::printf( "%s  0x%llX  (%zu slots scanned)\n", label, static_cast< unsigned long long >( container ), slots );

        std::vector< std::uint64_t > entries( slots );
        if ( !read( container, entries.data( ), slots * sizeof( std::uint64_t ) ) )
        {
            std::printf( "  the slot array is not readable in one go\n\n" );
            return stats;
        }

        std::unordered_set< std::uint64_t > unique;
        bool seen_data = false;

        for ( std::size_t i = 0; i < slots; ++i )
        {
            ++stats.scanned;

            if ( !entries[ i ] )
            {
                // A gap before any data is just an unused prefix. A gap after
                // data has started is the case that matters for the walk.
                if ( seen_data && stats.first_gap == 0 )
                    stats.first_gap = i;

                continue;
            }

            seen_data = true;
            ++stats.non_null;

            float position[ 3 ]{};
            float size[ 3 ]{};
            std::uint8_t flags = 0;

            if ( !looks_like_primitive( entries[ i ], position, size, flags ) )
                continue;

            ++stats.valid;
            stats.last_valid = i;
            unique.insert( entries[ i ] );

            // Bit 0x08 is CanCollide in the flag layout the table describes.
            if ( flags & 0x08 )
                ++stats.collidable;
        }

        stats.distinct = unique.size( );

        std::printf( "  non-null      : %zu\n", stats.non_null );
        std::printf( "  valid prim    : %zu\n", stats.valid );
        std::printf( "  collidable    : %zu\n", stats.collidable );
        std::printf( "  distinct addrs: %zu\n", stats.distinct );
        std::printf( "  last valid at : %zu\n", stats.last_valid );
        std::printf( "  first gap at  : %zu\n", stats.first_gap );
        std::printf( "\n" );

        return stats;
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
        std::printf( "OpenProcess failed: %lu\n", GetLastError( ) );
        return 1;
    }

    const std::uint64_t base = module_base( pid );

    std::uint64_t engine = 0, fake = 0, datamodel = 0, workspace = 0, world = 0, static_geometry = 0;

    read_value( base + off::VisualEnginePointer, engine );
    read_value( engine + off::VisualEngineFakeDataModel, fake );
    read_value( fake + off::RealDataModel, datamodel );
    read_value( datamodel + off::DataModelWorkspace, workspace );
    read_value( workspace + off::WorkspaceWorld, world );
    read_value( world + off::WorldStaticGeometry, static_geometry );

    std::printf( "pid %lu\n", pid );
    std::printf( "datamodel   0x%llX\n", static_cast< unsigned long long >( datamodel ) );
    std::printf( "workspace   0x%llX\n", static_cast< unsigned long long >( workspace ) );
    std::printf( "world       0x%llX\n\n", static_cast< unsigned long long >( world ) );

    // The three dynamic containers, plus the static one for comparison.
    std::uint64_t dyn[ 3 ]{};
    read_value( workspace + 0x348, dyn[ 0 ] );
    read_value( workspace + 0x350, dyn[ 1 ] );
    read_value( workspace + 0x358, dyn[ 2 ] );

    const stats_t static_stats = analyse( "static  (World+0x088)", static_geometry, 2048 );

    const stats_t a = analyse( "dynamic (Workspace+0x348)", dyn[ 0 ], 4096 );
    const stats_t b = analyse( "dynamic (Workspace+0x350)", dyn[ 1 ], 4096 );
    const stats_t c = analyse( "dynamic (Workspace+0x358)", dyn[ 2 ], 4096 );

    // Do the three overlap? If two containers return the same addresses, they
    // are views of one set and only one needs walking.
    std::printf( "overlap between the three dynamic containers:\n" );

    const auto compare = []( const char* left, std::uint64_t lc, const char* right, std::uint64_t rc )
    {
        if ( !lc || !rc )
        {
            std::printf( "  %s vs %s: one is null\n", left, right );
            return;
        }

        std::vector< std::uint64_t > le( 2048 ), re( 2048 );
        if ( !read( lc, le.data( ), le.size( ) * sizeof( std::uint64_t ) ) || !read( rc, re.data( ), re.size( ) * sizeof( std::uint64_t ) ) )
        {
            std::printf( "  %s vs %s: not readable\n", left, right );
            return;
        }

        std::unordered_set< std::uint64_t > set( le.begin( ), le.end( ) );

        std::size_t shared = 0;
        for ( const std::uint64_t value : re )
        {
            if ( value && set.count( value ) )
                ++shared;
        }

        std::printf( "  %s vs %s: %zu shared addresses\n", left, right, shared );
    };

    compare( "0x348", dyn[ 0 ], "0x350", dyn[ 1 ] );
    compare( "0x348", dyn[ 0 ], "0x358", dyn[ 2 ] );
    compare( "0x350", dyn[ 1 ], "0x358", dyn[ 2 ] );

    std::printf( "\n" );

    // The static container is what a wall lives in. Its collidable count is the
    // number that matters for occlusion.
    std::printf( "summary:\n" );
    std::printf( "  static collidable  : %zu\n", static_stats.collidable );
    std::printf( "  dynamic collidable : %zu / %zu / %zu\n", a.collidable, b.collidable, c.collidable );
    std::printf( "\n" );

    if ( static_stats.collidable == 0 )
        std::printf( "  the static container has no collidable geometry: walls are elsewhere\n" );

    CloseHandle( g_process );
    return 0;
}
