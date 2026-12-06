// Native lifecycle smoke test of our own launcher window. Never starts a product.
// Build without NDEBUG and without the launcher's requireAdministrator manifest.
#define wWinMain launcher_entry
#define RAVE_LICENSE_CREDENTIAL_TARGET L"rave/tests/desktop-no-license/v1"
#include "../launcher/launcher.cpp"
#undef wWinMain

#include <atomic>
#include <cassert>
#include <cstdio>
#include <thread>

namespace
{
    bool owned_window( HWND window )
    {
        DWORD owner = 0;
        return window && GetWindowThreadProcessId( window, &owner ) && owner == GetCurrentProcessId( );
    }

    bool send( HWND window, UINT message, WPARAM wparam = 0, LPARAM lparam = 0 )
    {
        DWORD_PTR result = 0;
        return owned_window( window ) && SendMessageTimeoutW( window, message, wparam, lparam,
                    SMTO_ABORTIFHUNG, 3000, &result ) != 0;
    }

    template< typename Predicate >
    bool until( Predicate predicate, DWORD timeout = 3000 )
    {
        const auto deadline = GetTickCount64( ) + timeout;
        do
        {
            if ( predicate( ) ) return true;
            Sleep( 10 );
        } while ( GetTickCount64( ) < deadline );
        return false;
    }
}

int wmain( )
{
    // Never restore, resize or close a separately running launcher.
    if ( FindWindowW( window_class, nullptr ) )
    {
        std::puts( "SKIP: another launcher window already exists; no window was touched" );
        return 77;
    }
    if ( const HANDLE existing = OpenMutexW( SYNCHRONIZE, FALSE, L"Local\\rave.launcher.desktop" ) )
    {
        CloseHandle( existing );
        std::puts( "SKIP: another launcher is starting or running; no window was touched" );
        return 77;
    }

    // Materialize the main thread's queue so watchdog failure can always stop it.
    MSG queue{};
    PeekMessageW( &queue, nullptr, WM_USER, WM_USER, PM_NOREMOVE );
    const DWORD main_thread = GetCurrentThreadId( );
    std::atomic_bool finished = false;
    std::atomic_int failure = 0;
    std::thread watchdog( [&]
    {
        HWND window = nullptr;
        const auto fail = [&]( int code )
        {
            failure.store( code );
            if ( owned_window( window ) ) PostMessageW( window, WM_CLOSE, 0, 0 );
            PostThreadMessageW( main_thread, WM_QUIT, 0, 0 );
        };
        if ( !until( [&]
            {
                if ( finished.load( ) ) return true;
                window = FindWindowW( window_class, nullptr );
                return window && IsWindowVisible( window );
            }, 10000 ) || finished.load( ) || !owned_window( window ) )
        {
            fail( 1 );
            return;
        }
        // Allow several real frames before exercising swapchain resize.
        Sleep( 150 );
        RECT original{};
        if ( !GetWindowRect( window, &original ) ) { fail( 2 ); return; }
        const int smaller_width = ( original.right - original.left ) * 4 / 5;
        const int smaller_height = int( smaller_width * launcher_ui::design_height / launcher_ui::design_width );
        if ( !SetWindowPos( window, nullptr, original.left, original.top,
                           smaller_width, smaller_height, SWP_NOZORDER | SWP_NOACTIVATE ) )
        { fail( 3 ); return; }
        if ( !send( window, WM_NULL ) ) { fail( 4 ); return; }
        Sleep( 150 );
        RECT resized{};
        if ( !GetWindowRect( window, &resized ) || resized.right - resized.left != smaller_width ||
             resized.bottom - resized.top != smaller_height )
        { fail( 5 ); return; }

        MONITORINFO monitor{ sizeof( MONITORINFO ) };
        if ( !GetMonitorInfoW( MonitorFromWindow( window, MONITOR_DEFAULTTONEAREST ), &monitor ) )
        { fail( 6 ); return; }
        RECT recommended{ monitor.rcWork.left - 200, monitor.rcWork.top - 200,
                          monitor.rcWork.left + 4600, monitor.rcWork.top + 5900 };
        // Match the monitor selection in the production WM_DPICHANGED handler.
        if ( !GetMonitorInfoW( MonitorFromRect( &recommended, MONITOR_DEFAULTTONEAREST ), &monitor ) ||
             !send( window, WM_DPICHANGED, MAKELONG( 192, 192 ), reinterpret_cast< LPARAM >( &recommended ) ) )
        { fail( 7 ); return; }
        Sleep( 150 );
        RECT clamped{};
        if ( !GetWindowRect( window, &clamped ) || clamped.left < monitor.rcWork.left ||
             clamped.top < monitor.rcWork.top || clamped.right > monitor.rcWork.right ||
             clamped.bottom > monitor.rcWork.bottom || clamped.right <= clamped.left ||
             clamped.bottom <= clamped.top )
        { fail( 8 ); return; }
        const LONG fit_width = clamped.right - clamped.left;
        const LONG fit_height = clamped.bottom - clamped.top;
        if ( fit_width > ( monitor.rcWork.right - monitor.rcWork.left ) * .94f + 1 ||
             fit_height > ( monitor.rcWork.bottom - monitor.rcWork.top ) * .94f + 1 ||
             std::abs( fit_height - fit_width * launcher_ui::design_height / launcher_ui::design_width ) > 2 )
        { fail( 9 ); return; }

        if ( !send( window, WM_SYSCOMMAND, SC_MINIMIZE ) ||
             !until( [&] { return IsIconic( window ) != FALSE; } ) )
        { fail( 10 ); return; }
        if ( !send( window, WM_SYSCOMMAND, SC_RESTORE ) ||
             !until( [&] { return IsIconic( window ) == FALSE; } ) )
        { fail( 11 ); return; }
        Sleep( 150 );
        if ( !send( window, WM_CLOSE ) ) { fail( 12 ); return; }
        if ( !until( [&] { return finished.load( ); } ) )
            fail( 13 );
    } );

    const int code = launcher_entry( GetModuleHandleW( nullptr ), nullptr, nullptr, SW_SHOWNORMAL );
    finished.store( true );
    watchdog.join( );
    if ( failure.load( ) )
        std::printf( "FAIL: native lifecycle stage %d (launcher exit %d)\n", failure.load( ), code );
    assert( failure.load( ) == 0 );
    assert( code == 0 );
    assert( device == nullptr && context == nullptr && swap_chain == nullptr && render_target == nullptr );
    assert( ImGui::GetCurrentContext( ) == nullptr );
    assert( !FindWindowW( window_class, nullptr ) );
    WNDCLASSEXW unregistered{ sizeof( WNDCLASSEXW ) };
    assert( !GetClassInfoExW( GetModuleHandleW( nullptr ), window_class, &unregistered ) );
    std::puts( "PASS: native launch, DX11 resize, oversized DPI clamp, minimize/restore, close, ImGui/DX11/window cleanup; no product launched" );
}
