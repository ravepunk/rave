#pragma once
#include <Windows.h>
#include <dwmapi.h>

// A compositor surface below DX11: only the background is blurred.
class menu_backdrop_t
{
    HWND window_ = nullptr;
    RECT bounds_{};
    bool visible_ = false;
    bool unavailable_ = false;
    bool excluded_ = false;

    static LRESULT CALLBACK procedure( HWND window, UINT message, WPARAM wparam, LPARAM lparam )
    {
        if ( message == WM_NCHITTEST ) return HTTRANSPARENT;
        if ( message == WM_MOUSEACTIVATE ) return MA_NOACTIVATE;
        if ( message == WM_ERASEBKGND ) return 1;
        return DefWindowProcW( window, message, wparam, lparam );
    }
    bool create( )
    {
        struct accent_policy_t { int state; int flags; DWORD tint; int animation; };
        struct attribute_data_t { int attribute; void* data; SIZE_T size; };
        using apply_t = BOOL ( WINAPI* )( HWND, attribute_data_t* );
        const auto apply = reinterpret_cast< apply_t >( GetProcAddress( GetModuleHandleW( L"user32.dll" ), "SetWindowCompositionAttribute" ) );
        BOOL composition = FALSE;
        if ( !apply || FAILED( DwmIsCompositionEnabled( &composition ) ) || !composition ) return false;
        WNDCLASSEXW type{};
        type.cbSize = sizeof( type ); type.lpfnWndProc = procedure;
        type.hInstance = GetModuleHandleW( nullptr ); type.lpszClassName = L"rave_menu_backdrop";
        if ( !RegisterClassExW( &type ) && GetLastError( ) != ERROR_CLASS_ALREADY_EXISTS ) return false;
        window_ = CreateWindowExW( WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | WS_EX_NOREDIRECTIONBITMAP,
            type.lpszClassName, L"rave menu backdrop", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, type.hInstance, nullptr );
        if ( !window_ ) return false;
        const MARGINS glass{ -1, -1, -1, -1 };
        DwmExtendFrameIntoClientArea( window_, &glass );
        // ACCENT_ENABLE_BLURBEHIND, WCA_ACCENT_POLICY. The extension is loaded
        // dynamically; a missing compositor feature leaves the backdrop hidden.
        // Cool navy tint over DWM's blur gives the menu a frosted-glass base
        // while leaving enough of the game visible through the material.
        // GradientColor is AABBGGRR, not AARRGGBB.
        accent_policy_t policy{ 3, 2, 0x663A2013, 0 };
        attribute_data_t attribute{ 19, &policy, sizeof( policy ) };
        if ( !apply( window_, &attribute ) ) { reset( ); return false; }
        return true;
    }
public:
    menu_backdrop_t( ) = default;
    menu_backdrop_t( const menu_backdrop_t& ) = delete;
    menu_backdrop_t& operator=( const menu_backdrop_t& ) = delete;
    ~menu_backdrop_t( ) { reset( ); }
    void sync( HWND overlay, bool enabled, bool exclude_capture = false )
    {
        if ( !enabled || !overlay || !IsWindowVisible( overlay ) )
        {
            if ( window_ && visible_ ) ShowWindow( window_, SW_HIDE );
            visible_ = false; return;
        }
        if ( unavailable_ ) return;
        if ( !window_ && !create( ) ) { unavailable_ = true; return; }
        if ( excluded_ != exclude_capture )
        {
            const DWORD desired = exclude_capture ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE;
            DWORD actual = WDA_NONE;
            if ( !SetWindowDisplayAffinity( window_, desired ) ||
                 !GetWindowDisplayAffinity( window_, &actual ) || actual != desired )
            {
                // Never leave a visible blur/tint surface in the recording when
                // exclusion was requested but could not be applied to this window.
                ShowWindow( window_, SW_HIDE ); visible_ = false; return;
            }
            excluded_ = exclude_capture;
        }
        RECT next{};
        if ( !GetWindowRect( overlay, &next ) ) return;
        if ( !visible_ || !EqualRect( &bounds_, &next ) )
        {
            // Insert immediately below the overlay without activation.
            SetWindowPos( window_, overlay, next.left, next.top, next.right-next.left, next.bottom-next.top,
                          SWP_NOACTIVATE | SWP_SHOWWINDOW );
            bounds_ = next; visible_ = true;
        }
    }
    void reset( )
    {
        if ( window_ ) DestroyWindow( window_ );
        window_ = nullptr; visible_ = false; unavailable_ = false; excluded_ = false;
        UnregisterClassW( L"rave_menu_backdrop", GetModuleHandleW( nullptr ) );
    }
    HWND window( ) const { return window_; }
};
