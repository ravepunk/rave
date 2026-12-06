// Probes whether the Workspace's primitive list is readable.
//
// The visible check needs the world's collision geometry: a ray from the camera
// to a bone, tested against the oriented boxes the client uses for parts. That
// geometry lives in World.Primitives, reached as
//
//     DataModel -> Workspace -> World -> Primitives
//
// with the offsets already in the table (Workspace::World, World::Primitives).
// This tool answers three questions that have to be settled before any of that
// code is worth writing:
//
//   1. Do the offsets resolve at all on a client with a game loaded?
//   2. Is the container an array of pointers, an array of embedded structs, or
//      a hash map? The layout decides how a primitive is reached.
//   3. How many primitives are there, and does a random sample look like valid
//      geometry (finite position, sane size)?
//
// Build:
//   cl /nologo /std:c++20 /EHsc /O2 /Fe:tools\primitives_probe.exe tools\primitives_probe.cpp user32.lib
//
// Run, with a game loaded:
//   tools\primitives_probe.exe

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <TlHelp32.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

// Offsets duplicated from the generated table. A probe that included the real
// header would need the whole project; keeping the handful it uses local makes
// it buildable on its own.
namespace off
{
    constexpr std::uint64_t FakeDataModelPointer = 0x8f64f10;
    constexpr std::uint64_t VisualEnginePointer = 0x8a07518;
    constexpr std::uint64_t RealDataModel = 0x1f8;
    constexpr std::uint64_t VisualEngineFakeDataModel = 0xaf0;
    constexpr std::uint64_t DataModelWorkspace = 0x168;
    constexpr std::uint64_t WorkspaceWorld = 0x400;
    constexpr std::uint64_t WorldPrimitives = 0x2c8;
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
        return ReadProcessMemory( g_process, reinterpret_cast< LPCVOID >( static_cast< std::uintptr_t >( address ) ), buffer, size, &got ) && got == size;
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

    [[nodiscard]] bool plausible_vector( const float v[ 3 ] )
    {
        for ( int i = 0; i < 3; ++i )
        {
            if ( !std::isfinite( v[ i ] ) )
                return false;

            // A position or size beyond this is not game geometry.
            if ( std::fabs( v[ i ] ) > 100000.0f )
                return false;
        }

        return true;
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
    std::printf( "pid %lu  base 0x%llX\n\n", pid, static_cast< unsigned long long >( base ) );

    // --- resolve the chain -------------------------------------------------

    std::uint64_t engine = 0, fake = 0, datamodel = 0, workspace = 0, world = 0, primitives = 0;

    if ( !read_value( base + off::VisualEnginePointer, engine ) || !engine )
    {
        std::printf( "VisualEngine pointer did not resolve\n" );
        return 1;
    }

    if ( !read_value( engine + off::VisualEngineFakeDataModel, fake ) || !fake )
    {
        std::printf( "VisualEngine->FakeDataModel did not resolve\n" );
        return 1;
    }

    if ( !read_value( fake + off::RealDataModel, datamodel ) || !datamodel )
    {
        std::printf( "RealDataModel did not resolve\n" );
        return 1;
    }

    std::printf( "datamodel  0x%llX\n", static_cast< unsigned long long >( datamodel ) );

    if ( !read_value( datamodel + off::DataModelWorkspace, workspace ) || !workspace )
    {
        std::printf( "DataModel->Workspace did not resolve  (no game loaded?)\n" );
        return 1;
    }

    std::printf( "workspace  0x%llX\n", static_cast< unsigned long long >( workspace ) );

    if ( !read_value( workspace + off::WorkspaceWorld, world ) || !world )
    {
        std::printf( "Workspace->World did not resolve\n" );
        return 1;
    }

    std::printf( "world      0x%llX\n", static_cast< unsigned long long >( world ) );

    if ( !read_value( world + off::WorldPrimitives, primitives ) || !primitives )
    {
        std::printf( "World->Primitives did not resolve\n" );
        return 1;
    }

    std::printf( "primitives 0x%llX\n\n", static_cast< unsigned long long >( primitives ) );

    // --- what shape is the container? --------------------------------------

    // Roblox uses a robin-hood style hash map for the primitive set. Its header
    // begins with the bucket array pointer and a count, and the entries are
    // 32 bytes: a hash, padding, then the primitive pointer.
    //
    // The same probe reads it as a plain pointer array first, because that is the
    // cheaper hypothesis and its failure is informative: if treating the first
    // word as an array yields nothing valid, the container is a map.

    std::uint64_t first = 0, second = 0, third = 0, fourth = 0;
    read_value( primitives, first );
    read_value( primitives + 8, second );
    read_value( primitives + 16, third );
    read_value( primitives + 24, fourth );

    std::printf( "container header:\n" );
    std::printf( "  +0x00 = 0x%llX\n", static_cast< unsigned long long >( first ) );
    std::printf( "  +0x08 = 0x%llX\n", static_cast< unsigned long long >( second ) );
    std::printf( "  +0x10 = 0x%llX\n", static_cast< unsigned long long >( third ) );
    std::printf( "  +0x18 = 0x%llX\n", static_cast< unsigned long long >( fourth ) );
    std::printf( "\n" );

    // Hypothesis A: the header is {begin, end, capacity} like the instance child
    // array. A byte span divisible by a pointer width and small enough to be
    // plausible points at an array.
    const bool span_plausible =
        first > 0x10000 && third > first && ( third - first ) % 8 == 0 && ( third - first ) < 0x4000000;

    std::printf( "hypothesis A (plain pointer array, {begin,end,capacity}):\n" );
    if ( span_plausible )
    {
        const std::size_t count = static_cast< std::size_t >( ( third - first ) / 8 );
        std::printf( "  span 0x%llX..0x%llX -> %zu entries\n",
                     static_cast< unsigned long long >( first ),
                     static_cast< unsigned long long >( third ),
                     count );

        std::vector< std::uint64_t > entries( count );
        if ( read( first, entries.data( ), count * sizeof( std::uint64_t ) ) )
        {
            std::size_t valid = 0;
            std::size_t checked = 0;

            for ( const std::uint64_t candidate : entries )
            {
                if ( !candidate || checked >= 8 )
                    continue;

                float position[ 3 ]{};
                float size[ 3 ]{};

                if ( !read( candidate + off::PrimitivePosition, position, sizeof( position ) ) )
                    continue;

                if ( !read( candidate + off::PrimitiveSize, size, sizeof( size ) ) )
                    continue;

                ++checked;

                if ( plausible_vector( position ) && plausible_vector( size ) )
                {
                    ++valid;
                    std::printf( "  [0x%llX] pos (%.1f, %.1f, %.1f)  size (%.1f, %.1f, %.1f)\n",
                                 static_cast< unsigned long long >( candidate ),
                                 position[ 0 ], position[ 1 ], position[ 2 ],
                                 size[ 0 ], size[ 1 ], size[ 2 ] );
                }
            }

            std::printf( "  %zu of %zu sampled entries look like primitives\n", valid, checked );
        }
        else
        {
            std::printf( "  the span is not readable in one go\n" );
        }
    }
    else
    {
        std::printf( "  not a plain array\n" );
    }

    std::printf( "\n" );

    // Hypothesis B: hash map. The first word is the bucket array, the second the
    // entry array or the count depending on the layout. Probing a few words at
    // +0x00 as an entry array is the cheap test.
    std::printf( "hypothesis B (hash map):\n" );

    if ( first > 0x10000 && first < 0x7FFFFFFFFFFF )
    {
        // Entries in Roblox's map are 32 bytes: hash at +0x00, key at +0x08, then
        // the value pointer at +0x18 for a set keyed by pointer.
        std::uint8_t buffer[ 32 * 16 ]{};
        if ( read( first, buffer, sizeof( buffer ) ) )
        {
            int printed = 0;

            for ( int i = 0; i < 16 && printed < 6; ++i )
            {
                std::uint64_t value = 0;
                std::memcpy( &value, buffer + i * 32 + 24, sizeof( value ) );

                if ( !value || value < 0x10000 )
                    continue;

                float position[ 3 ]{};
                if ( !read( value + off::PrimitivePosition, position, sizeof( position ) ) )
                    continue;

                if ( !plausible_vector( position ) )
                    continue;

                std::printf( "  entry %d -> 0x%llX  pos (%.1f, %.1f, %.1f)\n",
                             i,
                             static_cast< unsigned long long >( value ),
                             position[ 0 ], position[ 1 ], position[ 2 ] );

                ++printed;
            }

            if ( printed == 0 )
                std::printf( "  no plausible entries in the first 16 slots\n" );
        }
        else
        {
            std::printf( "  the bucket array is not readable\n" );
        }
    }
    else
    {
        std::printf( "  the first word is not a plausible pointer\n" );
    }

    CloseHandle( g_process );
    return 0;
}
