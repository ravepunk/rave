// Isolates whether click-through depends on the DirectComposition pipeline.
//
// Creates a window with exactly the overlay's extended style and hit-test
// behaviour but draws nothing: no D3D device, no swapchain, no composition
// visual. It fills the screen and stays topmost, then answers WM_NCHITTEST.
//
//   clicks pass through this window   -> the window setup is fine and the
//                                        problem is in the graphics pipeline
//   clicks do not pass through        -> the window setup itself is wrong
//
// A third mode places a solid rectangle over the screen using ordinary GDI
// painting, to separate "a topmost window exists" from "a composited swapchain
// exists".
//
// Build:
//   cl /nologo /std:c++20 /EHsc /O2 /Fe:tools\click_probe.exe tools\click_probe.cpp user32.lib gdi32.lib
//
// Run:
//   tools\click_probe.exe          plain window, no painting
//   tools\click_probe.exe paint    also fills with GDI

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <cstdio>
#include <cstring>

namespace
{
    bool g_paint = false;
    bool g_hit_transparent = true;

    LRESULT CALLBACK probe_proc( HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam )
    {
        switch ( msg )
        {
            case WM_NCHITTEST:
                return g_hit_transparent ? HTTRANSPARENT : HTCLIENT;

            case WM_PAINT:
            {
                PAINTSTRUCT ps{};
                HDC dc = BeginPaint( hwnd, &ps );

                RECT client{};
                GetClientRect( hwnd, &client );

                // A visible fill, so "nothing appears" and "clicks do not pass"
                // are distinguishable by eye.
                HBRUSH brush = CreateSolidBrush( RGB( 200, 30, 30 ) );
                FillRect( dc, &client, brush );
                DeleteObject( brush );

                EndPaint( hwnd, &ps );
                return 0;
            }

            case WM_DESTROY:
                PostQuitMessage( 0 );
                return 0;

            default:
                break;
        }

        return DefWindowProcA( hwnd, msg, wparam, lparam );
    }
}  // namespace

int main( int argc, char** argv )
{
    g_paint = ( argc > 1 && std::strcmp( argv[ 1 ], "paint" ) == 0 );

    WNDCLASSEXA wc{};
    wc.cbSize = sizeof( wc );
    wc.lpfnWndProc = probe_proc;
    wc.hInstance = GetModuleHandleA( nullptr );
    wc.lpszClassName = "click_probe_cls";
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

    // Exactly the overlay's style set, minus the graphics pipeline.
    HWND hwnd = CreateWindowExA(
        WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP,
        wc.lpszClassName,
        "click_probe",
        WS_POPUP,
        x,
        y,
        w,
        h,
        nullptr,
        nullptr,
        wc.hInstance,
        nullptr );

    if ( !hwnd )
    {
        std::printf( "CreateWindowExA failed: %lu\n", GetLastError( ) );
        return 2;
    }

    if ( g_paint )
        InvalidateRect( hwnd, nullptr, FALSE );

    ShowWindow( hwnd, SW_SHOW );
    UpdateWindow( hwnd );

    std::printf( "click_probe running\n" );
    std::printf( "  mode        : %s\n", g_paint ? "paint (GDI fill)" : "plain (no painting)" );
    std::printf( "  geometry    : %dx%d at (%d,%d)\n", w, h, x, y );
    std::printf( "  hit test    : HTTRANSPARENT\n" );
    std::printf( "\n" );
    std::printf( "Click on the desktop, on the taskbar, and in a browser window.\n" );
    std::printf( "Press END in this console to exit.\n" );

    // Message loop. END exits so the probe can always be dismissed by keyboard,
    // which keeps working even when clicks do not.
    while ( true )
    {
        MSG msg;
        while ( PeekMessageA( &msg, nullptr, 0, 0, PM_REMOVE ) )
        {
            if ( msg.message == WM_QUIT )
                return 0;

            TranslateMessage( &msg );
            DispatchMessageA( &msg );
        }

        if ( GetAsyncKeyState( VK_END ) & 0x8000 )
            break;

        Sleep( 10 );
    }

    DestroyWindow( hwnd );
    return 0;
}
