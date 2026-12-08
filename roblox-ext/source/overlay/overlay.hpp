#ifndef overlay_hpp
#define overlay_hpp

#include <Windows.h>

#include <d3d11.h>
#include <dcomp.h>
#include <dxgi1_2.h>
#include <dwmapi.h>

#include <wrl/client.h>

struct overlay_t
{
    HWND hwnd = nullptr;
    int width = 0;
    int height = 0;

    bool vsync = true;
    bool menu_open = false;
    // Native blur may become opaque on some Windows/compositor configurations.
    // Keep the separate desktop-sized backdrop opt-in; DX11 stays transparent.
    bool background_blur = false;
    bool insert_was_down = false;

    // Hide the overlay and stop the aimbot while the game is not focused.
    //
    // On by default: an overlay that stays on top of the desktop when the user
    // alt-tabs away is both visually wrong and, for the aimbot, actively harmful
    // -- it would move the cursor while the user is working in another window.
    //
    // Toggled from Settings. The menu itself keeps working either way, so the
    // option cannot strand the user with no way to turn it back off.
    bool hide_when_unfocused = true;

    // Last applied visibility, so ShowWindow is only called on a change.
    bool overlay_hidden = false;

    // Captures the wheel while the menu is open.
    //
    // The overlay receives no mouse messages: it is click-through and never
    // focused, so WM_MOUSEWHEEL is delivered to the game. Raw Input was tried as
    // a way to read it without focus, and it does deliver the event -- but raw
    // input gives every registered window its own copy and there is no way to
    // consume it, so the menu scrolled and the camera turned at the same time.
    //
    // A low-level mouse hook is the only mechanism that can stop the event before
    // the game sees it. It is installed for the lifetime of the overlay and does
    // nothing while the menu is closed, so the game's camera behaves normally
    // except when the menu is open and on screen.
    HHOOK mouse_hook = nullptr;

    // The hook runs on its own thread, which needs a message pump: a low-level
    // hook is dispatched through the installing thread's message queue, and a
    // thread that never pumps never receives a callback.
    HANDLE hook_thread = nullptr;
    DWORD hook_thread_id = 0;
    HANDLE hook_ready = nullptr;

    [[nodiscard]] bool install_mouse_hook( );
    void remove_mouse_hook( );

    // Best-effort Windows capture exclusion; status reflects native read-back.
    bool streamproof = false;
    bool streamproof_applied = false;
    DWORD streamproof_error = ERROR_SUCCESS;
    HWND streamproof_window = nullptr;
    bool streamproof_requested = false;
    bool streamproof_attempted = false;

    // End key. Posts WM_QUIT through DestroyWindow so the render loop exits
    // through its normal path and the worker threads are joined, rather than
    // being killed by TerminateProcess.
    int exit_key = 0x23;  // VK_END
    bool exit_was_down = false;
    bool exit_requested = false;

    // Consecutive Present failures. A swapchain that fails every frame would
    // otherwise spin forever with no way to stop it short of killing the process.
    int consecutive_present_failures = 0;

    Microsoft::WRL::ComPtr< ID3D11Device > device;
    Microsoft::WRL::ComPtr< ID3D11DeviceContext > context;
    Microsoft::WRL::ComPtr< IDXGISwapChain1 > swap_chain;
    Microsoft::WRL::ComPtr< ID3D11RenderTargetView > render_target;

    Microsoft::WRL::ComPtr< IDCompositionDevice > comp_device;
    Microsoft::WRL::ComPtr< IDCompositionTarget > comp_target;
    Microsoft::WRL::ComPtr< IDCompositionVisual > comp_visual;

    overlay_t( ) = default;

    overlay_t( const overlay_t& ) = delete;
    overlay_t& operator=( const overlay_t& ) = delete;

    [[nodiscard]] bool init( );
    [[nodiscard]] bool begin_frame( );
    void end_frame( );
    void shutdown( );

private:
    friend struct streamproof_fixture;
    [[nodiscard]] bool create_window( );
    [[nodiscard]] bool create_device( );
    [[nodiscard]] bool create_swap_chain( );
    [[nodiscard]] bool create_dcomp( );
    [[nodiscard]] bool create_render_target( );
    void release_render_target( );

    [[nodiscard]] bool resize_swap_chain( int new_width, int new_height );
    [[nodiscard]] bool rebuild_device( );
    void apply_ex_style( DWORD style );

    // Applies or clears WDA_EXCLUDEFROMCAPTURE on the overlay window, and
    // records whether the call actually took effect. Called every frame so a
    // toggle in the menu is honoured immediately; SetWindowDisplayAffinity is
    // cheap and idempotent, and the result is cached so the state is only
    // re-queried when the requested value changes.
    void apply_streamproof( );

    [[nodiscard]] bool poll_messages( );
    void update_menu_toggle( );
    void render_menu( );
};

inline overlay_t g_overlay;

#endif  // overlay_hpp
