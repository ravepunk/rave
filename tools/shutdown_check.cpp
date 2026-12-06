// Verifies the overlay's clean-shutdown path without a human at the keyboard.
//
// Launches roblox-ext.exe, waits for its overlay window, posts WM_CLOSE, and
// checks that the process exits on its own with code 0 within a deadline.
//
// WM_CLOSE reaches the same teardown the END key uses: the window procedure
// turns WM_DESTROY into WM_QUIT, poll_messages returns false, the render loop
// unwinds, and main() runs cache::stop() and datamodel_t::stop(), which join the
// worker threads before the process exits. A process that ignored the message,
// crashed in teardown, or left a worker blocking would either hang past the
// deadline or return a nonzero code.
//
// The END key itself cannot be exercised programmatically in every environment:
// SendInput for keyboard is blocked under some process confinement while mouse
// injection still works, so the keyboard route is not a reliable test signal.
// WM_CLOSE bypasses the input stack entirely and tests the part that matters.
//
// Build:
//   cl /nologo /std:c++20 /EHsc /O2 /Fe:tools\shutdown_check.exe tools\shutdown_check.cpp user32.lib
//
// Run:
//   tools\shutdown_check.exe path\to\roblox-ext.exe

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <cstdio>
#include <cstring>

namespace
{
    struct window_search_t
    {
        DWORD pid = 0;
        HWND found = nullptr;
    };

    BOOL CALLBACK find_overlay( HWND hwnd, LPARAM param )
    {
        auto* search = reinterpret_cast< window_search_t* >( param );

        DWORD pid = 0;
        GetWindowThreadProcessId( hwnd, &pid );
        if ( pid != search->pid )
            return TRUE;

        // Matching the class rather than enumerating by title avoids picking up
        // the console window the runtime allocates for a CUI subsystem binary.
        char class_name[ 64 ]{};
        GetClassNameA( hwnd, class_name, sizeof( class_name ) );

        if ( std::strcmp( class_name, "rave_overlay" ) == 0 )
        {
            search->found = hwnd;
            return FALSE;
        }

        return TRUE;
    }
}  // namespace

int main( int argc, char** argv )
{
    if ( argc < 2 )
    {
        std::printf( "usage: shutdown_check <path to roblox-ext.exe>\n" );
        return 2;
    }

    STARTUPINFOA startup{};
    startup.cb = sizeof( startup );

    PROCESS_INFORMATION process{};

    char command[ MAX_PATH + 64 ];
    std::snprintf( command, sizeof( command ), "\"%s\"", argv[ 1 ] );

    if ( !CreateProcessA( nullptr, command, nullptr, nullptr, FALSE, CREATE_NEW_CONSOLE, nullptr, nullptr, &startup, &process ) )
    {
        std::printf( "CreateProcess failed: %lu\n", GetLastError( ) );
        return 2;
    }

    std::printf( "launched pid %lu\n", process.dwProcessId );

    HWND overlay = nullptr;
    for ( int attempt = 0; attempt < 100 && !overlay; ++attempt )
    {
        Sleep( 100 );

        window_search_t search{};
        search.pid = process.dwProcessId;
        EnumWindows( find_overlay, reinterpret_cast< LPARAM >( &search ) );
        overlay = search.found;
    }

    if ( !overlay )
    {
        std::printf( "FAIL: window 'rave_overlay' never appeared\n" );
        TerminateProcess( process.hProcess, 1 );
        CloseHandle( process.hThread );
        CloseHandle( process.hProcess );
        return 1;
    }

    std::printf( "window 0x%p; posting WM_CLOSE\n", reinterpret_cast< void* >( overlay ) );

    const ULONGLONG start = GetTickCount64( );
    PostMessageA( overlay, WM_CLOSE, 0, 0 );

    const DWORD waited = WaitForSingleObject( process.hProcess, 5000 );
    const ULONGLONG elapsed = GetTickCount64( ) - start;

    DWORD exit_code = 0;
    GetExitCodeProcess( process.hProcess, &exit_code );

    int result = 0;

    if ( waited == WAIT_OBJECT_0 )
    {
        std::printf( "exited after %llu ms, code %lu\n", static_cast< unsigned long long >( elapsed ), exit_code );

        if ( exit_code == 0 )
            std::printf( "ok    clean exit through the normal path\n" );
        else
        {
            std::printf( "FAIL  exit code %lu, expected 0\n", exit_code );
            result = 1;
        }

        // The joins are notified, so teardown should be near-instant. A slow
        // exit means a worker is finishing a poll interval instead of being
        // woken by the condition variable.
        if ( elapsed > 1500 )
        {
            std::printf( "FAIL  %llu ms is too slow; workers are not signalled promptly\n",
                         static_cast< unsigned long long >( elapsed ) );
            result = 1;
        }
    }
    else
    {
        std::printf( "FAIL  still running after 5 s\n" );
        TerminateProcess( process.hProcess, 1 );
        result = 1;
    }

    CloseHandle( process.hThread );
    CloseHandle( process.hProcess );

    std::printf( "\n%s\n", result == 0 ? "shutdown path verified" : "SHUTDOWN PATH BROKEN" );
    return result;
}
