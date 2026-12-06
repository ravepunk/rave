// Determines which extended-style combination actually lets clicks through on
// this machine.
//
// The earlier click_probe established that WS_EX_TRANSPARENT without
// WS_EX_LAYERED does not pass clicks, in a window with no graphics pipeline at
// all. This probe walks the combinations so the answer is a measurement rather
// than a reading of the documentation.
//
// Each run creates one window with the given style, holds it for a few seconds,
// and prints what it is. The tester clicks on the desktop during that window.
// The result is judged by the tester, because no API reports whether a click was
// delivered to a window underneath.
//
// Build:
//   cl /nologo /std:c++20 /EHsc /O2 /Fe:tools\style_probe.exe tools\style_probe.cpp user32.lib gdi32.lib
//
// Run:
//   tools\style_probe.exe 1     WS_EX_TRANSPARENT
//   tools\style_probe.exe 2     WS_EX_LAYERED | WS_EX_TRANSPARENT
//   tools\style_probe.exe 3     WS_EX_LAYERED only
//   tools\style_probe.exe 4     LAYERED | TRANSPARENT | TOPMOST | NOACTIVATE | NOREDIRECTIONBITMAP

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace
{
    LRESULT CALLBACK probe_proc( HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam )
    {
        switch ( msg )
        {
            case WM_NCHITTEST:
                return HTTRANSPARENT;

            case WM_PAINT:
            {
                PAINTSTRUCT ps{};
                HDC dc = BeginPaint( hwnd, &ps );
                RECT client{};
                GetClientRect( hwnd, &client );
                HBRUSH brush = CreateSolidBrush( RGB( 40, 90, 200 ) );
                FillRect( dc, &client, brush );
                DeleteObject( brush );
                EndPaint( hwnd, &ps );
                return 0;
            }

            case WM_ERASEBKGND:
                return 1;

            default:
                break;
        }

        return DefWindowProcA( hwnd, msg, wparam, lparam );
    }

    [[nodiscard]] const char* describe( DWORD ex )
    {
        static char buffer[ 256 ];
        buffer[ 0 ] = '\0';

        auto append = []( const char* text )
        {
            std::strncat( buffer, text, sizeof( buffer ) - std::strlen( buffer ) - 1 );
            std::strncat( buffer, " ", sizeof( buffer ) - std::strlen( buffer ) - 1 );
        };

        if ( ex & WS_EX_TRANSPARENT ) append( "TRANSPARENT" );
        if ( ex & WS_EX_LAYERED ) append( "LAYERED" );
        if ( ex & WS_EX_TOPMOST ) append( "TOPMOST" );
        if ( ex & WS_EX_NOACTIVATE ) append( "NOACTIVATE" );
        if ( ex & WS_EX_NOREDIRECTIONBITMAP ) append( "NOREDIRECTIONBITMAP" );

        return buffer;
    }
}  // namespace

int main( int argc, char** argv )
{
    const int which = ( argc > 1 ) ? std::atoi( argv[ 1 ] ) : 0;

    DWORD ex_style = 0;
    const char* label = "";

    switch ( which )
    {
        case 1: ex_style = WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_NOACTIVATE; label = "TRANSPARENT only"; break;
        case 2: ex_style = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_NOACTIVATE; label = "LAYERED + TRANSPARENT"; break;
        case 3: ex_style = WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_NOACTIVATE; label = "LAYERED only"; break;
        case 4: ex_style = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP; label = "full set with LAYERED"; break;
        default:
            std::printf( "usage: style_probe <1|2|3|4>\n" );
            std::printf( "  1  TRANSPARENT only\n" );
            std::printf( "  2  LAYERED + TRANSPARENT\n" );
            std::printf( "  3  LAYERED only\n" );
            std::printf( "  4  full set with LAYERED (overlay's original style)\n" );
            return 2;
    }

    WNDCLASSEXA wc{};
    wc.cbSize = sizeof( wc );
    wc.lpfnWndProc = probe_proc;
    wc.hInstance = GetModuleHandleA( nullptr );
    wc.lpszClassName = "style_probe_cls";
    wc.hCursor = LoadCursorA( nullptr, IDC_ARROW );

    UnregisterClassA( wc.lpszClassName, wc.hInstance );
    if ( !RegisterClassExA( &wc ) )
    {
        std::printf( "RegisterClassExA failed: %lu\n", GetLastError( ) );
        return 2;
    }

    const int x = GetSystemMetrics( SM_XVIRTUALSCREEN );
    const int y = GetSystemMetrics( SM_YVIRTUALSCREEN );
    const int w = GetSystemMetrics( SM_CXVIRTUALSCREEN );
    const int h = GetSystemMetrics( SM_CYVIRTUALSCREEN );

    HWND hwnd = CreateWindowExA(
        ex_style, wc.lpszClassName, "style_probe", WS_POPUP, x, y, w, h, nullptr, nullptr, wc.hInstance, nullptr );

    if ( !hwnd )
    {
        std::printf( "CreateWindowExA failed: %lu\n", GetLastError( ) );
        return 2;
    }

    // A layered window needs an alpha attribute or it is not click-through at
    // all: the special behaviour of WS_EX_TRANSPARENT only applies to layered
    // windows, which is the whole point of this probe.
    if ( ex_style & WS_EX_LAYERED )
        SetLayeredWindowAttributes( hwnd, 0, 255, LWA_ALPHA );

    ShowWindow( hwnd, SW_SHOW );
    UpdateWindow( hwnd );

    std::printf( "style_probe  #%d  %s\n", which, label );
    std::printf( "  exstyle   : 0x%lX  (%s)\n", ex_style, describe( ex_style ) );
    std::printf( "  geometry  : %dx%d full screen, topmost\n", w, h );
    std::printf( "  hit test  : HTTRANSPARENT\n" );
    std::printf( "\n" );
    std::printf( "  CLICK ON THE DESKTOP / TASKBAR / A BROWSER NOW.\n" );
    std::printf( "  You have 8 seconds. Press END to exit early.\n" );
    std::printf( "\n" );

    const ULONGLONG deadline = GetTickCount64( ) + 8000;

    while ( GetTickCount64( ) < deadline )
    {
        MSG msg;
        while ( PeekMessageA( &msg, nullptr, 0, 0, PM_REMOVE ) )
        {
            TranslateMessage( &msg );
            DispatchMessageA( &msg );
        }

        if ( GetAsyncKeyState( VK_END ) & 0x8000 )
            break;

        Sleep( 10 );
    }

    DestroyWindow( hwnd );
    UnregisterClassA( wc.lpszClassName, wc.hInstance );

    std::printf( "done. Did clicks pass through? Run the next number and compare.\n" );
    return 0;
}
