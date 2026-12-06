#include <framework/entities/entities.hpp>
#include <framework/globals.hpp>
#include <framework/memory/native_api.hpp>
#include <framework/roblox/offsets_verify.hpp>
#include <framework/roblox/visibility.hpp>
#include <overlay/menu.hpp>
#include <overlay/overlay.hpp>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include "../../launcher/saved_license.hpp"
#include "../../launcher/license_service.hpp"
#include "../../launcher/hwid.hpp"
#include "../../launcher/process.hpp"
#include <shellapi.h>
#pragma comment(lib, "Shell32.lib")

namespace
{
    // Headless diagnostic run: attaches, resolves the DataModel, samples the
    // entity cache a few times, prints what it sees, and exits without creating a
    // window. Used to verify the read path without an interactive session.
    int run_probe( int seconds )
    {
        const auto deadline = std::chrono::steady_clock::now( ) + std::chrono::seconds( seconds );

        std::printf( "probe: running for %d s\n", seconds );

        datamodel_t::tick( );
        cache::tick( );
        visibility::start( );

        int last_entities = -1;
        std::size_t last_players = 0;

        while ( std::chrono::steady_clock::now( ) < deadline )
        {
            std::this_thread::sleep_for( std::chrono::milliseconds( 500 ) );

            const auto state = game_state::read( );
            const auto snapshot = cache::get_snapshot( );
            const int entities = static_cast< int >( snapshot.size( ) );

            if ( entities != last_entities )
            {
                last_entities = entities;
                std::printf( "entities: %d\n", entities );
                std::fflush( stdout );
            }

            if ( state.players.valid( ) && !last_players )
            {
                last_players = state.players.get_children( ).size( );
                std::printf( "players container resolved, %zu children\n", last_players );
                std::fflush( stdout );
            }
        }

        const auto state = game_state::read( );

        std::printf( "\n--- probe summary ---\n" );
        std::printf( "pid                 : %d\n", g_memory.pid );
        std::printf( "image base          : 0x%llX\n", static_cast< unsigned long long >( g_memory.base ) );        std::printf( "handle valid        : %s\n", g_memory.valid( ) ? "yes" : "no" );
        std::printf( "failed reads        : %llu  (buffered %llu, typed %llu)\n",
                     static_cast< unsigned long long >( g_memory.failed_reads( ) ),
                     static_cast< unsigned long long >( g_memory.failed_buffered_reads( ) ),
                     static_cast< unsigned long long >( g_memory.failed_typed_reads( ) ) );
        std::printf( "partial reads       : %llu\n", static_cast< unsigned long long >( g_memory.partial_read_count( ) ) );

        if ( g_heap_string_failure_count > 0 )
        {
            std::printf( "\nheap string failures : %zu recorded\n", g_heap_string_failure_count );

            const std::size_t shown = g_heap_string_failure_count < g_heap_string_failures.size( )
                                          ? g_heap_string_failure_count
                                          : g_heap_string_failures.size( );

            for ( std::size_t i = 0; i < shown; ++i )
            {
                const auto& f = g_heap_string_failures[ i ];
                std::printf( "  desc=0x%llX len=%llu cap=%llu ptr=0x%llX\n",
                             static_cast< unsigned long long >( f.address ),
                             static_cast< unsigned long long >( f.length ),
                             static_cast< unsigned long long >( f.capacity ),
                             static_cast< unsigned long long >( f.pointer ) );
            }
        }
        std::printf( "datamodel           : %s\n", state.has_datamodel ? "attached" : "not attached" );
        std::printf( "local player        : %s\n", state.has_local_player ? "resolved" : "not resolved" );
        std::printf( "entities            : %d\n", last_entities < 0 ? 0 : last_entities );
        std::printf( "version             : %s\n", state.datamodel.valid( ) ? "checked" : "n/a" );

        {
            std::shared_lock lock( g_game_mutex );
            std::printf( "version detail      : %s\n", game.status_line.empty( ) ? "(not checked)" : game.status_line.c_str( ) );
        }

        cache::stop( );
        datamodel_t::stop( );
        visibility::stop( );

        return 0;
    }
}  // namespace

int main( int argc, char** argv )
{
    // Gate every startup, including diagnostics, before any target access.
    auto key = saved_license::load();
    licensing::result entitlement;
    if (!key.empty())
    {
        licensing::http_provider provider(licensing::production_config());
        try { entitlement = provider.validate(key, hwid::machine_guid()); }
        catch (...) { entitlement.state = licensing::status::network_error; }
        SecureZeroMemory(key.data(), key.size());
        key.clear();
    }
    const bool licensed = entitlement.state == licensing::status::authorized;
    // This diagnostic exits here and can never enter the product loop.
    if (argc == 2 && std::strcmp(argv[1], "--license-check") == 0)
    {
        std::printf("license: %s\n", licensed ? "authorized" : "denied");
        return licensed ? 0 : 10;
    }
    if (!licensed)
    {
        if (entitlement.state == licensing::status::invalid_key || entitlement.state == licensing::status::expired)
            saved_license::clear();
        const auto launcher = launch_support::module_directory() + L"rave-launcher.exe";
        const auto opened = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", launcher.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
        if (opened <= 32)
            MessageBoxW(nullptr, L"Licença não validada. Abra o rave-launcher.exe para ativar. Mantenha os dois executáveis na mesma pasta.", L"rave", MB_OK | MB_ICONERROR);
        return 10;
    }
    // Arguments are parsed before anything prints. --report emits a single block
    // of text meant to be pasted somewhere, so the startup banner has to be
    // suppressed for it. Interleaving the two produces a report whose first six
    // lines are unrelated noise.
    bool quiet_startup = false;

    for ( int i = 1; i < argc; ++i )
    {
        if ( std::strcmp( argv[ i ], "--report" ) == 0 )
            quiet_startup = true;
    }

    // The syscall numbers are resolved before anything touches target memory. If
    // resolution fails the process exits with a message instead of reading from
    // a guessed syscall number and reporting an empty game.
    const std::uint32_t resolved = native_api::resolve( );
    if ( resolved == 0 )
    {
        std::fprintf( stderr, "syscall resolution failed: none of the ntdll exports could be decoded\n" );
        return 1;
    }

    if ( !quiet_startup )
    {
        std::printf( "syscalls: %s (SSN read=0x%X write=0x%X alloc=0x%X)\n",
                     native_api::status_string( ),
                     native_api::info( native_api::call_id::read_virtual_memory ).ssn,
                     native_api::info( native_api::call_id::write_virtual_memory ).ssn,
                     native_api::info( native_api::call_id::alloc_virtual_memory ).ssn );

        std::printf( "trampolines: base=0x%llX size=%zu\n",
                     static_cast< unsigned long long >( native_api::trampoline_base( ) ),
                     native_api::trampoline_size( ) );

        for ( int i = 0; i < static_cast< int >( native_api::call_id::count ); ++i )
        {
            const auto& call = native_api::info( static_cast< native_api::call_id >( i ) );
            std::printf( "  %-26s ssn=0x%04X ntdll_syscall=0x%llX tramp=0x%llX %s\n",
                         call.ntdll_export,
                         call.ssn,
                         static_cast< unsigned long long >( call.syscall_instruction ),
                         static_cast< unsigned long long >( call.trampoline ),
                         call.direct ? "direct" : "far" );
        }

        // The redirect target is not a console, so stdout is block buffered.
        // Without this the diagnostics never reach the file when the process is
        // stopped while the render loop is still running.
        std::fflush( stdout );
    }

    if ( !native_api::ready( ) )
    {
        std::fprintf( stderr, "warning: %u of %zu syscalls resolved; memory reads may fail\n", resolved, static_cast< size_t >( native_api::call_id::count ) );
        std::fflush( stderr );
    }

    for ( int i = 1; i < argc; ++i )
    {
        if ( std::strcmp( argv[ i ], "--probe" ) == 0 )
        {
            int seconds = 10;
            if ( i + 1 < argc )
            {
                const int parsed = std::atoi( argv[ i + 1 ] );
                if ( parsed > 0 && parsed <= 600 )
                    seconds = parsed;
            }
            return run_probe( seconds );
        }

        if ( std::strcmp( argv[ i ], "--report" ) == 0 )
        {
            int seconds = 3;
            if ( i + 1 < argc )
            {
                const int parsed = std::atoi( argv[ i + 1 ] );
                if ( parsed > 0 && parsed <= 600 )
                    seconds = parsed;
            }

            // The collector reads state the worker threads publish, so the
            // process has to attach and sample before the report is meaningful.
            // Reporting immediately would print zeros for everything.
            //
            // visibility::start is included: without it the report always showed
            // "geometry boxes: 0", which reads as a broken geometry cache when the
            // thread simply was not running in this mode.
            datamodel_t::tick( );
            cache::tick( );

            // Wait for the attach before starting the clock, not after.
            //
            // The datamodel worker sleeps 500 ms before its first poll, so with
            // a short --report everything below ran against an unattached process
            // and the report showed "geometry stage: no process handle". That is
            // indistinguishable from a broken geometry chain, and it sent an
            // earlier investigation chasing the wrong problem.
            //
            // A fixed sleep long enough to cover the poll would also work, but it
            // would spend that time even when the attach is instant, and would
            // still be a guess. Wait on the actual condition instead.
            const auto attach_deadline = std::chrono::steady_clock::now( ) + std::chrono::seconds( 15 );
            while ( !g_memory.valid( ) && std::chrono::steady_clock::now( ) < attach_deadline )
                std::this_thread::sleep_for( std::chrono::milliseconds( 50 ) );

            visibility::start( );
            std::this_thread::sleep_for( std::chrono::seconds( seconds ) );

            const std::string report = menu::build_diagnostics_report( );

            cache::stop( );
            datamodel_t::stop( );
            visibility::stop( );

            // Same text the "Copy diagnostics" button puts on the clipboard. One
            // source, so the console and the clipboard cannot disagree.
            std::fputs( report.c_str( ), stdout );
            std::fflush( stdout );
            return 0;
        }

        if ( std::strcmp( argv[ i ], "--help" ) == 0 )
        {
            std::printf( "\nusage: roblox-ext [--probe [seconds]] [--report [seconds]]\n"
                         "  (no arguments)   run the overlay; INSERT toggles the menu\n"
                         "  --probe [n]      attach and print diagnostics for n seconds, no window\n"
                         "  --report [n]     attach for n seconds, then print the full report\n" );
            return 0;
        }
    }

    if ( !g_overlay.init( ) )
        return 1;

    datamodel_t::tick( );
    cache::tick( );
    visibility::start( );

    while ( g_overlay.begin_frame( ) )
    {
        g_overlay.end_frame( );
    }

    cache::stop( );
    datamodel_t::stop( );
    visibility::stop( );
    g_overlay.shutdown( );

    return 0;
}
