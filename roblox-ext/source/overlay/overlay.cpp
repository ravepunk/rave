#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#include <features/aimbot.hpp>
#include <features/visuals.hpp>
#include <framework/build_tag.hpp>
#include <framework/globals.hpp>
#include <framework/roblox/visibility.hpp>
#include <framework/memory/native_api.hpp>
#include <framework/roblox/visual_engine.hpp>
#include <overlay/assets/font_inter_medium.h>
#include <overlay/menu.hpp>
#include <overlay/menu_backdrop.hpp>
#include <overlay/overlay.hpp>
#include <overlay/preview.hpp>
#include <overlay/status_bar.hpp>
#include <overlay/ui_style.hpp>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

#pragma comment( lib, "d3d11.lib" )
#pragma comment( lib, "dxgi.lib" )
#pragma comment( lib, "dcomp.lib" )
#pragma comment( lib, "dwmapi.lib" )

namespace
{
    // Class and title come from the build tag so a given binary is identifiable
    // in a window listing, not only by its file name.
    menu_backdrop_t menu_backdrop;
    constexpr const char* window_class = "rave_overlay";
    constexpr const char* window_title = build_tag::product;

    // Confirmed working by tools/style_probe.cpp, which builds a window with no
    // graphics pipeline so nothing else can be responsible:
    //
    //   TRANSPARENT                                     clicks blocked
    //   LAYERED + TRANSPARENT + TOPMOST + NOACTIVATE    clicks pass
    //
    // WS_EX_LAYERED is what makes WS_EX_TRANSPARENT behave as click-through;
    // without it the flag is inert and the overlay swallows every click.
    constexpr DWORD overlay_ex_style = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_NOACTIVATE;
}  // namespace

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler( HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam );

static LRESULT CALLBACK wnd_proc( HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam )
{
    switch ( msg )
    {
        // Take the mouse while the menu is open.
        //
        // WM_NCHITTEST is what decides whether a click reaches this window or the
        // one underneath; WS_EX_TRANSPARENT alone does not, it only affects paint
        // order. Answering HTCLIENT for the whole window while the menu is open
        // would block the rest of the machine, so the answer is HTCLIENT only
        // while the menu is open and HTTRANSPARENT otherwise.
        //
        // The cursor position and buttons are fed to ImGui directly from
        // GetCursorPos and GetAsyncKeyState in begin_frame, so widget interaction
        // does not depend on the message path; this handler is here so the click
        // is not delivered to the game underneath while the user is aiming at a
        // slider.
        case WM_NCHITTEST:
            return g_overlay.menu_open ? HTCLIENT : HTTRANSPARENT;

        // Wheel messages are deliberately NOT handled here.
        //
        // Measured: with the overlay at full screen, unfocused, layered and
        // transparent, a wheel rolled over it produces zero WM_MOUSEWHEEL, zero
        // WM_MOUSEHWHEEL and zero WM_MOUSEMOVE. The window receives no mouse
        // messages at all -- the wheel goes to the focused window, which is the
        // game, and movement goes nowhere because the window is click-through.
        //
        // Handling WM_MOUSEWHEEL here would therefore be dead code. The wheel is
        // read from the system in begin_frame instead, the same way the cursor
        // Wheel input is deliberately not handled here, and the overlay does not
        // register for background raw input either.
        //
        // RIDEV_INPUTSINK was tried: it delivers the wheel to this window without
        // focus, and the menu scrolled. It does not stop the game from receiving
        // the same event, because raw input gives every registered window its own
        // copy -- there is no way to consume it. So scrolling the menu also turned
        // the camera, which is worse than not scrolling at all.
        //
        // The only way to block the wheel is a low-level mouse hook, which installs
        // a system-wide intercept. The menu carries a scrollbar instead, driven by
        // the cursor position the overlay already tracks for its widgets. No hook,
        // and the game's camera stays still.
        case WM_DESTROY:
            PostQuitMessage( 0 );
            return 0;

        case WM_SYSCOMMAND:
            // Block the system menu so alt-space cannot pull the overlay into a
            // modal state.
            if ( ( wparam & 0xfff0 ) == SC_KEYMENU )
                return 0;
            break;

        case WM_DPICHANGED:
        {
            const RECT* suggested = reinterpret_cast< const RECT* >( lparam );
            SetWindowPos(
                hwnd,
                nullptr,
                suggested->left,
                suggested->top,
                suggested->right - suggested->left,
                suggested->bottom - suggested->top,
                SWP_NOZORDER | SWP_NOACTIVATE );
            return 0;
        }

        default:
            break;
    }

    if ( ImGui_ImplWin32_WndProcHandler( hwnd, msg, wparam, lparam ) )
        return true;

    return DefWindowProcA( hwnd, msg, wparam, lparam );
}

void overlay_t::apply_streamproof( )
{
    if ( !hwnd ) return;
    if ( streamproof_attempted && streamproof_window == hwnd && streamproof_requested == streamproof ) return;
    streamproof_window = hwnd;
    streamproof_requested = streamproof;
    streamproof_attempted = true;
    streamproof_error = ERROR_SUCCESS;
    const DWORD desired = streamproof ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE;
    if ( !SetWindowDisplayAffinity( hwnd, desired ) )
    {
        streamproof_error = GetLastError( );
        streamproof_applied = false;
        return;
    }
    DWORD actual = WDA_NONE;
    if ( !GetWindowDisplayAffinity( hwnd, &actual ) )
    {
        streamproof_error = GetLastError( );
        streamproof_applied = false;
        return;
    }
    streamproof_applied = actual == WDA_EXCLUDEFROMCAPTURE;
    if ( actual != desired ) streamproof_error = ERROR_NOT_SUPPORTED;
}

void overlay_t::apply_ex_style( DWORD style )
{
    SetWindowLongPtrA( hwnd, GWL_EXSTYLE, static_cast< LONG_PTR >( style ) );

    // A changed extended style is not honoured until the frame is recalculated.
    // Without SWP_FRAMECHANGED the transparent/noactivate toggle silently does
    // nothing on a window that is already visible.
    SetWindowPos( hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED );
}

bool overlay_t::create_window( )
{
    const HINSTANCE instance = GetModuleHandleA( nullptr );

    // Unregister first: a previous run that crashed before shutdown leaves the
    // class registered, and RegisterClassExA then fails with ERROR_CLASS_ALREADY_EXISTS.
    UnregisterClassA( window_class, instance );

    WNDCLASSEXA wc{};
    wc.cbSize = sizeof( wc );
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorA( nullptr, IDC_ARROW );
    wc.lpszClassName = window_class;

    if ( !RegisterClassExA( &wc ) )
        return false;

    // Span the whole virtual desktop so the overlay also covers secondary
    // monitors. SM_CXSCREEN only reports the primary display.
    //
    // A smaller window can be requested through ROBLOX_EXT_WINDOWED. When it is
    // set the overlay occupies a fixed box in the top-left instead of the whole
    // desktop, which makes it possible to reach the rest of the machine while
    // diagnosing an input problem. A full-screen topmost window that misbehaves
    // otherwise leaves no way to interact with anything.
    const bool windowed_test = std::getenv( "ROBLOX_EXT_WINDOWED" ) != nullptr;

    int origin_x = GetSystemMetrics( SM_XVIRTUALSCREEN );
    int origin_y = GetSystemMetrics( SM_YVIRTUALSCREEN );
    width = GetSystemMetrics( SM_CXVIRTUALSCREEN );
    height = GetSystemMetrics( SM_CYVIRTUALSCREEN );

    if ( windowed_test )
    {
        origin_x = 0;
        origin_y = 0;
        width = 900;
        height = 600;
    }

    if ( width < 1 || height < 1 )
    {
        width = GetSystemMetrics( SM_CXSCREEN );
        height = GetSystemMetrics( SM_CYSCREEN );
    }

    if ( width < 1 || height < 1 )
        return false;

    hwnd = CreateWindowExA(
        overlay_ex_style,
        window_class,
        window_title,
        WS_POPUP,
        origin_x,
        origin_y,
        width,
        height,
        nullptr,
        nullptr,
        instance,
        nullptr );

    if ( !hwnd )
        return false;

    // Required for WS_EX_LAYERED to behave as a transparent overlay at all.
    //
    // A layered window without an alpha attribute set is not composited the way
    // the flag implies, and the click-through behaviour of WS_EX_TRANSPARENT does
    // not engage. LWA_ALPHA with 255 keeps the window fully opaque where it
    // paints, which is what the DirectComposition visual provides; the attribute
    // is here for the flag semantics, not to fade anything.
    if ( !SetLayeredWindowAttributes( hwnd, 0, 255, LWA_ALPHA ) )
    {
        DestroyWindow( hwnd );
        hwnd = nullptr;
        return false;
    }

    // Extends the DWM frame over the client area so the DXGI alpha channel is
    // respected instead of being composited against an opaque backdrop.
    MARGINS margins{ -1, -1, -1, -1 };
    DwmExtendFrameIntoClientArea( hwnd, &margins );

    // Shown before the swapchain is attached: SetContent on a hidden window
    // leaves the first composed frame stale.
    ShowWindow( hwnd, SW_SHOW );
    UpdateWindow( hwnd );

    return true;
}

bool overlay_t::create_device( )
{
    constexpr D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };

    D3D_FEATURE_LEVEL obtained = D3D_FEATURE_LEVEL_11_0;
    const HRESULT hr = D3D11CreateDevice(
        nullptr,
        D3D_DRIVER_TYPE_HARDWARE,
        nullptr,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT,
        levels,
        ARRAYSIZE( levels ),
        D3D11_SDK_VERSION,
        device.GetAddressOf( ),
        &obtained,
        context.GetAddressOf( ) );

    return SUCCEEDED( hr ) && device && context;
}

bool overlay_t::create_swap_chain( )
{
    Microsoft::WRL::ComPtr< IDXGIDevice > dxgi_device;
    if ( FAILED( device.As( &dxgi_device ) ) )
        return false;

    Microsoft::WRL::ComPtr< IDXGIAdapter > adapter;
    if ( FAILED( dxgi_device->GetAdapter( adapter.GetAddressOf( ) ) ) )
        return false;

    Microsoft::WRL::ComPtr< IDXGIFactory2 > factory;
    if ( FAILED( adapter->GetParent( __uuidof( IDXGIFactory2 ), reinterpret_cast< void** >( factory.GetAddressOf( ) ) ) ) )
        return false;

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = static_cast< UINT >( width );
    desc.Height = static_cast< UINT >( height );
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;

    return SUCCEEDED( factory->CreateSwapChainForComposition( device.Get( ), &desc, nullptr, swap_chain.GetAddressOf( ) ) );
}

bool overlay_t::create_dcomp( )
{
    Microsoft::WRL::ComPtr< IDXGIDevice > dxgi_device;
    if ( FAILED( device.As( &dxgi_device ) ) )
        return false;

    if ( FAILED( DCompositionCreateDevice( dxgi_device.Get( ), __uuidof( IDCompositionDevice ), reinterpret_cast< void** >( comp_device.GetAddressOf( ) ) ) ) )
        return false;

    if ( FAILED( comp_device->CreateTargetForHwnd( hwnd, TRUE, comp_target.GetAddressOf( ) ) ) )
        return false;

    if ( FAILED( comp_device->CreateVisual( comp_visual.GetAddressOf( ) ) ) )
        return false;

    if ( FAILED( comp_visual->SetContent( swap_chain.Get( ) ) ) )
        return false;

    if ( FAILED( comp_target->SetRoot( comp_visual.Get( ) ) ) )
        return false;

    return SUCCEEDED( comp_device->Commit( ) );
}

bool overlay_t::create_render_target( )
{
    Microsoft::WRL::ComPtr< ID3D11Texture2D > back_buffer;
    if ( FAILED( swap_chain->GetBuffer( 0, __uuidof( ID3D11Texture2D ), reinterpret_cast< void** >( back_buffer.GetAddressOf( ) ) ) ) )
        return false;

    return SUCCEEDED( device->CreateRenderTargetView( back_buffer.Get( ), nullptr, render_target.GetAddressOf( ) ) );
}

void overlay_t::release_render_target( )
{
    render_target.Reset( );
}

// A flip-model swapchain refuses ResizeBuffers while a render target view on its
// back buffer is alive, so the view is dropped first and rebuilt afterwards.
bool overlay_t::resize_swap_chain( int new_width, int new_height )
{
    if ( !swap_chain || new_width < 1 || new_height < 1 )
        return false;

    if ( new_width == width && new_height == height && render_target )
        return true;

    release_render_target( );
    context->OMSetRenderTargets( 0, nullptr, nullptr );

    if ( FAILED( swap_chain->ResizeBuffers( 0, static_cast< UINT >( new_width ), static_cast< UINT >( new_height ), DXGI_FORMAT_UNKNOWN, 0 ) ) )
        return false;

    width = new_width;
    height = new_height;

    if ( !create_render_target( ) )
        return false;

    if ( comp_device )
        comp_device->Commit( );

    return true;
}

bool overlay_t::install_mouse_hook( )
{
    if ( mouse_hook )
        return true;

    hook_ready = CreateEventW( nullptr, TRUE, FALSE, nullptr );
    if ( !hook_ready )
        return false;

    // The hook lives on its own thread for a specific reason: a low-level hook is
    // dispatched through the installing thread's message queue, so the thread that
    // installs it must pump messages for the callback ever to run. The render
    // thread cannot do that -- it presents frames, it does not pump -- so the hook
    // gets a thread whose only job is to pump.
    hook_thread = CreateThread(
        nullptr,
        0,
        []( LPVOID parameter ) -> DWORD
        {
            auto* self = static_cast< overlay_t* >( parameter );

            self->mouse_hook = SetWindowsHookExW(
                WH_MOUSE_LL,
                []( int code, WPARAM wparam, LPARAM lparam ) -> LRESULT
                {
                    // A negative code means the hook must pass the event on
                    // untouched; the documentation requires this check.
                    if ( code < 0 )
                        return CallNextHookEx( nullptr, code, wparam, lparam );

                    // The wheel is swallowed only while the menu is on screen.
                    // With the menu closed the hook does nothing at all, which is
                    // what keeps the game's camera behaving normally.
                    if ( wparam == WM_MOUSEWHEEL && g_overlay.menu_open )
                    {
                        const auto* info = reinterpret_cast< const MSLLHOOKSTRUCT* >( lparam );
                        const short delta = static_cast< short >( HIWORD( info->mouseData ) );

                        // Feed the menu. The event is then dropped, so the game
                        // never sees it and the camera stays still.
                        ImGui::GetIO( ).AddMouseWheelEvent(
                            0.0f, static_cast< float >( delta ) / static_cast< float >( WHEEL_DELTA ) );

                        return 1;
                    }

                    return CallNextHookEx( nullptr, code, wparam, lparam );
                },
                0,
                0 );

            // Recorded before the ready event, so a caller that wakes on the event
            // can rely on the id already being set. Setting the event first would
            // leave a window in which remove_mouse_hook reads zero and posts
            // nothing, and the thread would then never exit.
            self->hook_thread_id = GetCurrentThreadId( );

            SetEvent( self->hook_ready );

            // Pumps until the thread is asked to stop. GetMessage returns 0 for
            // WM_QUIT, which remove_mouse_hook posts.
            MSG message{};
            while ( GetMessageW( &message, nullptr, 0, 0 ) > 0 )
            {
                TranslateMessage( &message );
                DispatchMessageW( &message );
            }

            return 0;
        },
        this,
        0,
        nullptr );

    if ( !hook_thread )
    {
        CloseHandle( hook_ready );
        hook_ready = nullptr;
        return false;
    }

    // Wait for the thread to report whether the hook was actually installed. A
    // failure here means the wheel will not work, which is worth knowing rather
    // than discovering when the menu does not scroll.
    WaitForSingleObject( hook_ready, 2000 );

    return mouse_hook != nullptr;
}

void overlay_t::remove_mouse_hook( )
{
    if ( !hook_thread )
        return;

    // Posting WM_QUIT ends the pump, which lets the thread unhook and exit.
    if ( hook_thread_id )
        PostThreadMessageW( hook_thread_id, WM_QUIT, 0, 0 );

    WaitForSingleObject( hook_thread, 2000 );

    CloseHandle( hook_thread );
    hook_thread = nullptr;
    hook_thread_id = 0;

    // The hook is removed from the owning thread; if the thread already exited,
    // removing it here is still correct and harmless.
    if ( mouse_hook )
    {
        UnhookWindowsHookEx( mouse_hook );
        mouse_hook = nullptr;
    }

    if ( hook_ready )
    {
        CloseHandle( hook_ready );
        hook_ready = nullptr;
    }
}

bool overlay_t::poll_messages( )
{
    MSG msg{};
    while ( PeekMessageA( &msg, nullptr, 0, 0, PM_REMOVE ) )
    {
        TranslateMessage( &msg );
        DispatchMessageA( &msg );

        if ( msg.message == WM_QUIT )
            return false;
    }
    return true;
}

void overlay_t::update_menu_toggle( )
{
    // End key requests shutdown. DestroyWindow posts WM_DESTROY, the window
    // procedure turns that into WM_QUIT, poll_messages returns false, and the
    // render loop exits through its normal path -- which runs the worker joins.
    // A plain exit() or TerminateProcess would skip that and leave the datamodel
    // thread able to touch g_memory while main() tears it down.
    if ( exit_key > 0 && exit_key <= 0xFF )
    {
        const bool end_down = ( GetAsyncKeyState( exit_key ) & 0x8000 ) != 0;

        if ( end_down && !exit_was_down )
        {
            exit_requested = true;

            // Cleared before destroying so shutdown() below does not call
            // DestroyWindow a second time on a dead handle and then unregister
            // the class while the first destruction is still in flight.
            HWND closing = hwnd;
            hwnd = nullptr;

            DestroyWindow( closing );
            return;
        }

        exit_was_down = end_down;
    }

    const bool insert_down = ( GetAsyncKeyState( VK_INSERT ) & 0x8000 ) != 0;
    if ( insert_down && !insert_was_down )
    {
        menu_open = !menu_open;

        // No style change and no focus change on toggle.
        //
        // The window keeps WS_EX_TRANSPARENT | WS_EX_NOACTIVATE for its whole
        // life, and WM_NCHITTEST alone decides whether the overlay takes the
        // mouse for this point. Toggling WS_EX_TRANSPARENT here was a second
        // mechanism for the same thing, and the two could disagree: the style
        // removal was instant while the hit-test answer depended on menu_open
        // being read from this same function, so an odd key state could leave the
        // window non-transparent with the menu closed -- which is exactly "the
        // overlay covers the screen and swallows every click".
        //
        // SetForegroundWindow and SetFocus were removed earlier for the same
        // reason: they hand activation to a topmost window and WS_EX_NOACTIVATE
        // does not take it back, so the machine becomes unusable until Alt+Tab.
        //
        // Keyboard input does not need any of this. INSERT and END are polled
        // through GetAsyncKeyState, which is global and ignores focus.
    }
    insert_was_down = insert_down;
}

void overlay_t::render_menu( )
{
    menu::render( );
}


bool overlay_t::init( )
{
    if ( !create_window( ) || !create_device( ) || !create_swap_chain( ) || !create_dcomp( ) || !create_render_target( ) )
    {
        shutdown( );
        return false;
    }

    // Installed once, before the first frame. The hook is inert while the menu is
    // closed, so it has no effect on the game until the menu is opened.
    //
    // A failure is not fatal: the menu still works, only the wheel inside it does
    // not. Reported so the reason is visible rather than being discovered when the
    // menu does not scroll.
    if ( !install_mouse_hook( ) )
        std::fprintf( stderr, "warning: mouse hook not installed; the menu wheel will not work\n" );

    // The menu scrolls with the wheel and with its own scrollbar. The wheel is
    // captured by the hook above; without it the event reaches the game and turns
    // the camera.

    IMGUI_CHECKVERSION( );
    ImGui::CreateContext( );

    ImGuiIO& io = ImGui::GetIO( );
    io.IniFilename = nullptr;

    // Inter Medium from the supplied menu, embedded for portable installation.
    ImFontConfig font_config{};
    font_config.FontDataOwnedByAtlas = false;
    font_config.OversampleH = 3;
    font_config.OversampleV = 2;
    io.Fonts->AddFontFromMemoryTTF( font_inter_medium, sizeof( font_inter_medium ), 14.0f,
                                  &font_config, io.Fonts->GetGlyphRangesDefault( ) );
    ui::apply_style( );

    if ( !ImGui_ImplWin32_Init( hwnd ) )
    {
        shutdown( );
        return false;
    }

    if ( !ImGui_ImplDX11_Init( device.Get( ), context.Get( ) ) )
    {
        shutdown( );
        return false;
    }

    return true;
}

bool overlay_t::begin_frame( )
{
    if ( !poll_messages( ) )
        return false;

    update_menu_toggle( );

    // DestroyWindow was called above. The swapchain and the render target are
    // still alive but the window they compose into is not, so this frame must not
    // be submitted; returning false unwinds the loop and lets main() run shutdown.
    if ( exit_requested )
        return false;

    apply_streamproof( );

    // Follow the game's focus.
    //
    // The overlay is topmost and covers the desktop, so without this it sits over
    // whatever the user switched to. Hiding it also stops the aimbot, which is
    // the part that matters: aiming moves the real cursor, and doing that while
    // the user is working in another window is not acceptable.
    //
    // The menu is exempt so the option can always be turned back off; an option
    // that hides its own switch is a trap.
    {
        const bool game_focused = aimbot_t::game_is_foreground( );
        const bool should_hide = hide_when_unfocused && !game_focused && !menu_open;

        if ( should_hide != overlay_hidden )
        {
            overlay_hidden = should_hide;
            ShowWindow( hwnd, should_hide ? SW_HIDE : SW_SHOWNOACTIVATE );

            // The swapchain keeps rendering while the window is hidden; only the
            // window is taken off screen. Presenting to a hidden composition
            // target costs nothing and avoids a device rebuild on the way back.
        }
    }

    // React to a desktop size change, not to a difference between the window and
    // the desktop.
    //
    // The previous test compared width/height against the virtual desktop, which
    // is only equivalent while the window happens to span it exactly. Any other
    // window size -- including the ROBLOX_EXT_WINDOWED diagnostic box -- made the
    // condition true on every single frame, so ResizeBuffers ran at frame rate
    // and immediately reverted the window to full screen. A failed resize left
    // width unchanged, so it retried forever.
    //
    // Tracking the last seen desktop size separately means the swapchain is only
    // resized when the desktop actually changed, which is the event this was
    // meant to catch (monitor plugged in, resolution changed).
    static int last_desktop_width = 0;
    static int last_desktop_height = 0;

    const int desktop_width = GetSystemMetrics( SM_CXVIRTUALSCREEN );
    const int desktop_height = GetSystemMetrics( SM_CYVIRTUALSCREEN );

    if ( desktop_width > 0 && desktop_height > 0 &&
         ( desktop_width != last_desktop_width || desktop_height != last_desktop_height ) )
    {
        last_desktop_width = desktop_width;
        last_desktop_height = desktop_height;

        // The window spans the desktop in the normal case, so it is resized with
        // it. A smaller diagnostic window is left alone: it is deliberately not
        // the desktop size.
        if ( width == desktop_width || height == desktop_height )
            (void)resize_swap_chain( desktop_width, desktop_height );
    }

    menu_backdrop.sync( hwnd, background_blur && menu_open && !overlay_hidden, streamproof );

    ImGui_ImplDX11_NewFrame( );
    ImGui_ImplWin32_NewFrame( );

    // Supply the cursor and button state directly.
    //
    // ImGui_ImplWin32_NewFrame updates io.MousePos only when the overlay is the
    // foreground window:
    //
    //     HWND focused_window = ::GetForegroundWindow();
    //     const bool is_app_focused = (focused_window == bd->hWnd);
    //     if (is_app_focused) { ...read the cursor... }
    //
    // The overlay can never satisfy that test. WS_EX_NOACTIVATE exists so the
    // game keeps focus, which is what makes the game's own mouse input work. The
    // consequence is that io.MousePos keeps its initial value, (-FLT_MAX,
    // -FLT_MAX), for the lifetime of the process: the menu draws and every click
    // is evaluated at a point that is not on screen, so no widget ever reacts.
    //
    // That is the exact reported symptom -- INSERT opens the menu because it is
    // polled through GetAsyncKeyState, while nothing inside the menu responds.
    //
    // This runs after the backend and before ImGui::NewFrame, which is where the
    // ImGui documentation says a backend's assumptions may be corrected.
    {
        ImGuiIO& io = ImGui::GetIO( );

        // The backend reports focus from WM_SETFOCUS / WM_KILLFOCUS, and the
        // overlay receives the kill case constantly. ImGui gates some input
        // handling on this flag, so it is forced on while the menu is open.
        if ( menu_open )
            io.AddFocusEvent( true );

        POINT cursor{};
        if ( hwnd && GetCursorPos( &cursor ) && ScreenToClient( hwnd, &cursor ) )
            io.AddMousePosEvent( static_cast< float >( cursor.x ), static_cast< float >( cursor.y ) );

        // Edge-triggered. ImGui derives a press from the transition, so sending
        // an unchanged value every frame would swallow the down and up edges and
        // no widget would ever see a click.
        static bool previous[ 3 ] = { false, false, false };
        const int buttons[ 3 ] = { VK_LBUTTON, VK_RBUTTON, VK_MBUTTON };

        for ( int i = 0; i < 3; ++i )
        {
            const bool down = ( GetAsyncKeyState( buttons[ i ] ) & 0x8000 ) != 0;

            if ( down != previous[ i ] )
            {
                io.AddMouseButtonEvent( i, down );
                previous[ i ] = down;
            }
        }
    }

    ImGui::NewFrame( );

    visual_engine_t::frame_t frame{};
    const auto engine = visual_engine_t::get( );

    // refresh() failing means the VisualEngine pointer or its view state could
    // not be read. render() then clears its own view state and draws nothing,
    // while the menu still shows the diagnostics for the last attempt.
    const bool frame_ok = engine.valid( ) && frame.refresh( engine );
    visuals.render( frame, frame_ok );

    // The aimbot runs after the ESP so its target highlight wins on top, and it
    // moves the cursor before ImGui renders the frame that shows where the
    // cursor now is.
    //
    // It only runs while the game is focused. The check is repeated here rather
    // than relying on the overlay being hidden, because the two are separate
    // options: with hide_when_unfocused off the window stays visible, and aiming
    // at a game the user is not looking at would move the cursor out from under
    // whatever they are actually doing.
    if ( frame_ok && !menu_open && aimbot.enabled && aimbot_t::game_is_foreground( ) )
    {
        (void)aimbot.update( frame );
        visuals.draw_aim_overlay( ImGui::GetBackgroundDrawList( ) );
    }

    // Status bar. Measured values, refreshed here rather than on a timer so the
    // frame rate reflects the frame that is being drawn.
    {
        const double now = ImGui::GetTime( );
        static double previous = 0.0;

        const float delta = previous > 0.0 ? static_cast< float >( now - previous ) : 0.0f;
        previous = now;

        status_bar.tick( delta );

        if ( status_bar.enabled && status_bar.show_place )
            status_bar.refresh_place_version( );

        status_bar.geometry_ready = visibility::box_count( ) > 0;
        status_bar.render( );

    }

    // The preview reads the live settings and calls the same drawing functions the
    // ESP uses, so what it shows is what the overlay draws. It sits beside the
    // menu because its controls do.
    preview.render( visuals );

    if ( menu_open )
        render_menu( );

    ImGui::Render( );

    if ( !context || !render_target )
        return true;

    constexpr float clear[ 4 ] = { 0.f, 0.f, 0.f, 0.f };
    ID3D11RenderTargetView* rtv = render_target.Get( );
    context->ClearRenderTargetView( rtv, clear );
    context->OMSetRenderTargets( 1, &rtv, nullptr );

    D3D11_VIEWPORT vp{};
    vp.Width = static_cast< float >( width );
    vp.Height = static_cast< float >( height );
    vp.MaxDepth = 1.f;
    context->RSSetViewports( 1, &vp );

    ImGui_ImplDX11_RenderDrawData( ImGui::GetDrawData( ) );

    return true;
}

void overlay_t::end_frame( )
{
    if ( !swap_chain )
        return;

    // A composition swapchain is scan-out driven by DWM, not by the swapchain
    // itself, so Present always uses interval 0. Pacing is done explicitly:
    //
    //   Present(0, 0)   submit the frame
    //   DwmFlush()      block until DWM has composed it
    //
    // Flushing *before* Present, which is where this call used to sit, blocks
    // while the frame is still in the back buffer, so the compositor only sees
    // it at the following vblank -- a full frame of added latency. After Present
    // the flush instead bounds the loop to the compositor rate without that
    // penalty. Without any pacing the loop spins thousands of times a second and
    // burns a core for no benefit.
    const HRESULT hr = swap_chain->Present( 0, 0 );

    if ( hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET )
    {
        // TDR or driver update. Rebuild the device chain so the overlay survives
        // instead of Present failing forever. A failure here leaves the overlay
        // without a swapchain, which end_frame tolerates on the next call.
        (void)rebuild_device( );
        return;
    }

    if ( FAILED( hr ) )
    {
        // Any other failure is counted rather than ignored. A swapchain that
        // fails every frame while the loop keeps presenting is a hang from the
        // user's point of view, and the only way out would be killing the
        // process. After enough consecutive failures the overlay requests its
        // own shutdown so main() can unwind cleanly.
        if ( ++consecutive_present_failures > 120 )
            exit_requested = true;

        return;
    }

    consecutive_present_failures = 0;

    if ( vsync )
    {
        DwmFlush( );
        return;
    }

    // VSync off means "do not wait for the compositor", not "spin as fast as the
    // CPU allows". A short sleep keeps the loop responsive to the menu without
    // monopolising a core.
    std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
}

bool overlay_t::rebuild_device( )
{
    release_render_target( );

    comp_visual.Reset( );
    comp_target.Reset( );
    comp_device.Reset( );
    swap_chain.Reset( );
    context.Reset( );
    device.Reset( );

    if ( !create_device( ) || !create_swap_chain( ) || !create_dcomp( ) || !create_render_target( ) )
        return false;

    ImGui_ImplDX11_Shutdown( );
    ImGui_ImplDX11_Init( device.Get( ), context.Get( ) );

    return true;
}

void overlay_t::shutdown( )
{
    // Removed first, before the ImGui context is destroyed: the hook callback
    // feeds the ImGui input queue, and a callback arriving after the queue is gone
    // would write to freed memory.
    menu_backdrop.reset( );
    remove_mouse_hook( );

    menu::reset( );

    // Cleared explicitly before the window is destroyed so the state is not left
    // claiming capture is excluded. DestroyWindow drops the affinity anyway, but
    // restoring it makes the intent explicit and covers the case where the window
    // outlives a partial shutdown.
    if ( hwnd && streamproof_applied )
    {
        SetWindowDisplayAffinity( hwnd, WDA_NONE );
        streamproof_applied = false;
    }

    if ( ImGui::GetCurrentContext( ) )
    {
        ImGui_ImplDX11_Shutdown( );
        ImGui_ImplWin32_Shutdown( );
        ImGui::DestroyContext( );
    }

    release_render_target( );

    comp_visual.Reset( );
    comp_target.Reset( );
    comp_device.Reset( );
    swap_chain.Reset( );
    context.Reset( );
    device.Reset( );

    if ( hwnd )
    {
        DestroyWindow( hwnd );
        hwnd = nullptr;
    }

    UnregisterClassA( window_class, GetModuleHandleA( nullptr ) );

    width = 0;
    height = 0;
}


