#include "aimbot.hpp"

#include <Windows.h>

#include <algorithm>
#include <cmath>
#include <vector>

// The Windows headers define min and max as macros, which breaks std::max below.
// windows.h is included before <algorithm>, so the macros are in scope by the
// time it is parsed.
#undef min
#undef max

#include <framework/entities/entities.hpp>
#include <framework/roblox/visibility.hpp>

namespace
{
    // Roblox renders into a sub-rect of its client area; the window rect is only
    // an approximation. The viewport offset is measured once per session and
    // cached, keyed on the window handle and its size so a resize invalidates it.
    struct viewport_cache_t
    {
        HWND hwnd = nullptr;
        int client_width = 0;
        int client_height = 0;
        float render_width = 0.0f;
        float render_height = 0.0f;
        int offset_x = 0;
        int offset_y = 0;
        int width = 0;
        int height = 0;
        bool valid = false;
    };

    viewport_cache_t g_viewport{};
    HWND g_target_window = nullptr;
    unsigned long long g_window_search_tick = 0;

    // Walks the process's top-level windows and picks the largest visible one.
    // Roblox creates several helper windows (systray, IME); the render window is
    // the big visible one.
    struct window_search_t
    {
        DWORD pid = 0;
        HWND best = nullptr;
        long best_area = 0;
    };

    BOOL CALLBACK enum_window_proc( HWND hwnd, LPARAM param )
    {
        auto* search = reinterpret_cast< window_search_t* >( param );

        DWORD window_pid = 0;
        GetWindowThreadProcessId( hwnd, &window_pid );
        if ( window_pid != search->pid )
            return TRUE;

        if ( !IsWindowVisible( hwnd ) )
            return TRUE;

        RECT rect{};
        if ( !GetClientRect( hwnd, &rect ) )
            return TRUE;

        const long width = rect.right - rect.left;
        const long height = rect.bottom - rect.top;
        const long area = width * height;

        if ( area > search->best_area && width > 16 && height > 16 )
        {
            search->best_area = area;
            search->best = hwnd;
        }

        return TRUE;
    }

    [[nodiscard]] HWND locate_game_window( )
    {
        if ( g_memory.pid <= 0 )
            return nullptr;

        // Cached handle is reused while it stays valid, so the enumeration runs
        // once instead of every frame.
        if ( g_target_window && IsWindow( g_target_window ) )
        {
            DWORD window_pid = 0;
            GetWindowThreadProcessId( g_target_window, &window_pid );
            if ( window_pid == static_cast< DWORD >( g_memory.pid ) && IsWindowVisible( g_target_window ) )
                return g_target_window;
        }

        // Enumerating windows is not free; retry at most twice a second.
        const unsigned long long now = GetTickCount64( );
        if ( now - g_window_search_tick < 500 )
            return nullptr;

        g_window_search_tick = now;

        window_search_t search{};
        search.pid = static_cast< DWORD >( g_memory.pid );

        EnumWindows( enum_window_proc, reinterpret_cast< LPARAM >( &search ) );

        g_target_window = search.best;
        return g_target_window;
    }

    // Locates the render viewport inside the client area.
    //
    // The client rect is not always the render area. In fullscreen the client
    // can differ from the window by a fixed inset, and assuming the two are equal
    // produces a constant vertical offset in the ESP -- which is what was
    // reported after pressing F11: the boxes stayed the same size but sat above
    // the character.
    //
    // The render target's aspect ratio is the authority here. VisualEngine
    // reports the resolution it renders at; if the client rect's aspect does not
    // match, the client is letterboxed and the difference is split evenly, which
    // is how Roblox lays out its viewport when the window and the render size
    // disagree.
    void refresh_viewport( HWND hwnd, const vector2& render_dims )
    {
        RECT client{};
        if ( !GetClientRect( hwnd, &client ) )
        {
            g_viewport.valid = false;
            return;
        }

        const int client_width = client.right - client.left;
        const int client_height = client.bottom - client.top;

        if ( g_viewport.valid && g_viewport.hwnd == hwnd && g_viewport.client_width == client_width &&
             g_viewport.client_height == client_height && g_viewport.render_width == render_dims.x &&
             g_viewport.render_height == render_dims.y )
            return;

        g_viewport = viewport_cache_t{};
        g_viewport.hwnd = hwnd;
        g_viewport.client_width = client_width;
        g_viewport.client_height = client_height;
        g_viewport.render_width = render_dims.x;
        g_viewport.render_height = render_dims.y;
        g_viewport.offset_x = 0;
        g_viewport.offset_y = 0;
        g_viewport.width = client_width;
        g_viewport.height = client_height;

        // Reconcile the client rect with the render resolution. Both dimensions
        // are checked independently: a mismatch in one axis only means a bar on
        // that axis only.
        if ( render_dims.x >= 1.0f && render_dims.y >= 1.0f && client_width > 0 && client_height > 0 )
        {
            const float client_aspect = static_cast< float >( client_width ) / static_cast< float >( client_height );
            const float render_aspect = render_dims.x / render_dims.y;

            // Tolerance of half a percent: below that the difference is rounding
            // and treating it as letterboxing would shift by a subpixel.
            const float tolerance = 0.005f;

            if ( render_aspect > client_aspect * ( 1.0f + tolerance ) )
            {
                // Render is wider than the client: bars top and bottom.
                const int scaled_height = static_cast< int >( static_cast< float >( client_width ) / render_aspect );
                const int bar = ( client_height - scaled_height ) / 2;

                if ( bar > 0 )
                {
                    g_viewport.offset_y = bar;
                    g_viewport.height = scaled_height;
                }
            }
            else if ( render_aspect < client_aspect * ( 1.0f - tolerance ) )
            {
                // Render is taller than the client: bars left and right.
                const int scaled_width = static_cast< int >( static_cast< float >( client_height ) * render_aspect );
                const int bar = ( client_width - scaled_width ) / 2;

                if ( bar > 0 )
                {
                    g_viewport.offset_x = bar;
                    g_viewport.width = scaled_width;
                }
            }
        }

        g_viewport.valid = g_viewport.width > 0 && g_viewport.height > 0;
    }

    // Window origin on the desktop, in physical pixels. GetClientRect gives
    // client-relative coordinates, so the client origin has to be converted
    // separately; this is the correct pair for a window that is not at 0,0 and
    // for per-monitor DPI.
    [[nodiscard]] bool client_to_screen( HWND hwnd, const vector2& client, POINT& out )
    {
        POINT origin{ 0, 0 };
        if ( !ClientToScreen( hwnd, &origin ) )
            return false;

        out.x = origin.x + static_cast< LONG >( std::lround( client.x ) );
        out.y = origin.y + static_cast< LONG >( std::lround( client.y ) );
        return true;
    }

    // Maps a VisualEngine-space point (the render viewport) to desktop
    // coordinates. The viewport is assumed to fill the client area unless a
    // future measurement refines offset/width/height, in which case this scales
    // accordingly.
    [[nodiscard]] bool viewport_to_screen( HWND hwnd, const vector2& viewport_point, const vector2& render_dims, POINT& out )
    {
        if ( !g_viewport.valid || render_dims.x < 1.f || render_dims.y < 1.f )
            return false;

        const vector2 client{
            g_viewport.offset_x + viewport_point.x * ( static_cast< float >( g_viewport.width ) / render_dims.x ),
            g_viewport.offset_y + viewport_point.y * ( static_cast< float >( g_viewport.height ) / render_dims.y ),
        };

        return client_to_screen( hwnd, client, out );
    }

    // Maps a desktop point into VisualEngine viewport space, the inverse of
    // viewport_to_screen. Everything that compares the cursor against a projected
    // bone has to happen in this space: ImGui reports the cursor in overlay
    // coordinates, which cover the whole virtual desktop, while the projection
    // produces viewport-relative coordinates. Comparing the two directly is off
    // by the window origin plus any letterboxing.
    [[nodiscard]] bool screen_to_viewport( HWND hwnd, const POINT& screen, const vector2& render_dims, vector2& out )
    {
        if ( !g_viewport.valid || render_dims.x < 1.f || render_dims.y < 1.f )
            return false;

        POINT origin{ 0, 0 };
        if ( !ClientToScreen( hwnd, &origin ) )
            return false;

        const float client_x = static_cast< float >( screen.x - origin.x ) - static_cast< float >( g_viewport.offset_x );
        const float client_y = static_cast< float >( screen.y - origin.y ) - static_cast< float >( g_viewport.offset_y );

        out.x = client_x * ( render_dims.x / static_cast< float >( g_viewport.width ) );
        out.y = client_y * ( render_dims.y / static_cast< float >( g_viewport.height ) );

        return true;
    }

    struct candidate_t
    {
        const entity_t* entity = nullptr;
        vector3 world{};
        vector2 screen{};
        float screen_distance = 0.f;
        float world_distance = 0.f;
        float health_ratio = 1.f;
        const char* bone_key = "";
    };

    // Picks the aim point for one entity according to the configured bone mode.
    // `aim_cursor` is in viewport space, matching what the projection produces.
    [[nodiscard]] bool resolve_aim_point(
        const visual_engine_t::frame_t& frame,
        const entity_t& entity,
        aim_bone_t bone_mode,
        const vector2& aim_cursor,
        vector3& world_out,
        const char*& key_out )
    {
        const bone_t* head = nullptr;
        const bone_t* root = nullptr;

        for ( const auto& bone : entity.bones )
        {
            if ( bone.key == "Head" )
                head = &bone;
            else if ( bone.key == "HumanoidRootPart" )
                root = &bone;
        }

        switch ( bone_mode )
        {
            case aim_bone_t::head:
            {
                // Head preferred, root as fallback. R6 rigs and ragdolled
                // characters can lack a Head part.
                const bone_t* chosen = head ? head : root;
                if ( !chosen || !chosen->primitive )
                    return false;

                if ( !g_memory.try_read( chosen->primitive + Offsets::Primitive::Position, world_out ) )
                    return false;

                key_out = head ? "Head" : "HumanoidRootPart";
                return true;
            }

            case aim_bone_t::root:
            {
                if ( !root || !root->primitive )
                    return false;

                if ( !g_memory.try_read( root->primitive + Offsets::Primitive::Position, world_out ) )
                    return false;

                key_out = "HumanoidRootPart";
                return true;
            }

            case aim_bone_t::nearest_bone:
            default:
            {
                // Whichever bone projects closest to the cursor wins. Cheap: the
                // read is one vector3 per bone and the projection is already
                // needed for the FOV test.
                float best = 3.4e38f;
                bool found = false;

                for ( const auto& bone : entity.bones )
                {
                    if ( !bone.primitive )
                        continue;

                    vector3 position{};
                    if ( !g_memory.try_read( bone.primitive + Offsets::Primitive::Position, position ) )
                        continue;

                    vector2 projected{};
                    if ( !frame.world_to_screen_clamped( position, projected ) )
                        continue;

                    const float dx = projected.x - aim_cursor.x;
                    const float dy = projected.y - aim_cursor.y;
                    const float distance = dx * dx + dy * dy;

                    if ( distance < best )
                    {
                        best = distance;
                        world_out = position;
                        key_out = bone.key.c_str( );
                        found = true;
                    }
                }

                return found;
            }
        }
    }

    [[nodiscard]] float health_ratio_of( const entity_t& entity )
    {
        if ( !entity.humanoid )
            return 1.f;

        float health = 0.f;
        float max_health = 0.f;
        if ( !g_memory.try_read( entity.humanoid + Offsets::Humanoid::Health, health ) )
            return 1.f;
        if ( !g_memory.try_read( entity.humanoid + Offsets::Humanoid::MaxHealth, max_health ) )
            return 1.f;

        if ( max_health <= 0.f )
            return 1.f;

        return std::clamp( health / max_health, 0.f, 1.f );
    }

    // A hidden cursor alone also occurs during third-person camera dragging.
    // Require the camera to be close to the local head before using relative input.
    [[nodiscard]] bool first_person_view( const visual_engine_t::frame_t& frame,
                                           const std::vector< entity_t >& snapshot )
    {
        if ( !frame.has_camera )
            return false;
        for ( const auto& entity : snapshot )
        {
            if ( !entity.self )
                continue;
            for ( const auto& part : entity.bones )
            {
                if ( part.key != "Head" || !part.primitive )
                    continue;
                vector3 head{};
                if ( !g_memory.try_read( part.primitive + Offsets::Primitive::Position, head ) )
                    return false;
                const float distance = head.dist_to( frame.camera_position );
                return std::isfinite( distance ) && distance <= 2.0f;
            }
        }
        return false;
    }

    [[nodiscard]] bool cursor_is_free( )
    {
        if ( ( GetAsyncKeyState( VK_RBUTTON ) & 0x8000 ) != 0 )
            return false;
        CURSORINFO info{};
        info.cbSize = sizeof( info );
        if ( !GetCursorInfo( &info ) || ( info.flags & CURSOR_SHOWING ) == 0 )
            return false;
        RECT clip{};
        if ( !GetClipCursor( &clip ) )
            return false;
        return clip.right - clip.left > 2 && clip.bottom - clip.top > 2;
    }

    [[nodiscard]] bool send_mouse_move( const POINT& current, const POINT& target, bool first_person = false )
    {
        if ( first_person )
        {
            if ( target.x == current.x && target.y == current.y )
                return true;
            INPUT input{};
            input.type = INPUT_MOUSE;
            input.mi.dx = std::clamp( target.x - current.x, -64L, 64L );
            input.mi.dy = std::clamp( target.y - current.y, -64L, 64L );
            input.mi.dwFlags = MOUSEEVENTF_MOVE;
            return SendInput( 1, &input, sizeof( input ) ) == 1;
        }
        if ( !cursor_is_free( ) )
            return false;
        if ( target.x == current.x && target.y == current.y )
            return true;
        // SetCursorPos changes the pointer location without SendInput's raw
        // movement stream. Camera input stays under the game's own control.
        return SetCursorPos( target.x, target.y ) != FALSE;
    }
}  // namespace

bool aimbot_t::held( ) const noexcept
{
    if ( activation_key <= 0 || activation_key > 0xFF )
        return false;

    // GetAsyncKeyState, not ImGui's key state: the overlay window is
    // input-transparent most of the time, so ImGui never sees these presses.
    return ( GetAsyncKeyState( activation_key ) & 0x8000 ) != 0;
}

bool aimbot_t::update( const visual_engine_t::frame_t& frame )
{
    last_had_target = false;
    cursor_blocked_by_camera = false;
    last_first_person = false;

    // Reset every frame. A stale count would make a filter that stopped running
    // look the same as one that ran and rejected everything.
    last_candidates_seen = 0;
    last_candidates_visible = 0;
    last_visibility_ran = false;

    if ( !enabled || !held( ) )
        return false;

    if ( frame.dimensions.x < 1.f || frame.dimensions.y < 1.f )
        return false;

    const HWND hwnd = locate_game_window( );
    if ( !hwnd )
        return false;

    refresh_viewport( hwnd, frame.dimensions );

    const std::vector< entity_t > snapshot = cache::get_snapshot( );
    if ( snapshot.empty( ) )
        return false;

    const bool first_person = first_person_view( frame, snapshot );
    last_first_person = first_person;
    if ( !first_person && !cursor_is_free( ) )
    {
        cursor_blocked_by_camera = true;
        return false;
    }

    // The cursor, in desktop coordinates.
    //
    // GetCursorPos, not ImGui::GetMousePos(): while the menu is closed the
    // overlay window carries WS_EX_TRANSPARENT | WS_EX_NOACTIVATE and never
    // receives WM_MOUSEMOVE, so ImGui's MousePos stays frozen at whatever it was
    // when the menu was last open -- or at (-FLT_MAX, -FLT_MAX) if it never was.
    // Every FOV measurement and every screen-space comparison would then be
    // against a stale point, which is why aiming only worked with the menu open.
    POINT mouse_point{};
    if ( !first_person && !GetCursorPos( &mouse_point ) )
        return false;

    // The cursor, expressed in the same space the projection produces. All FOV
    // and sorting work happens here; only the final destination is converted back
    // to desktop coordinates.
    vector2 mouse{};
    if ( first_person )
    {
        mouse = { frame.dimensions.x * 0.5f, frame.dimensions.y * 0.5f };
        if ( !viewport_to_screen( hwnd, mouse, frame.dimensions, mouse_point ) )
            return false;
    }
    else if ( !screen_to_viewport( hwnd, mouse_point, frame.dimensions, mouse ) )
        return false;

    // The cursor may sit outside the Roblox window entirely. Comparing against a
    // projected bone then would still "work" arithmetically but the FOV gate
    // would be measured against a point that is not on the client at all.
    if ( mouse.x < 0.f || mouse.y < 0.f || mouse.x > frame.dimensions.x || mouse.y > frame.dimensions.y )
        return false;

    vector3 local_position{};
    bool have_local = false;

    std::vector< candidate_t > candidates;
    candidates.reserve( snapshot.size( ) );

    for ( const auto& entity : snapshot )
    {
        if ( entity.self )
        {
            // The local player's root doubles as the distance origin, and is
            // skipped as a target.
            for ( const auto& bone : entity.bones )
            {
                if ( bone.key == "HumanoidRootPart" && bone.primitive )
                {
                    have_local = g_memory.try_read( bone.primitive + Offsets::Primitive::Position, local_position );
                    break;
                }
            }

            continue;
        }

        // Dead characters keep their Humanoid for a moment after being killed.
        // Aiming at one wastes the pull, so it is skipped.
        //
        // Gated on health_valid: an entity whose health could not be read is not
        // treated as dead, or a transient read failure would silently disable the
        // aimbot for that player.
        if ( ignore_dead && entity.health_valid && entity.dead )
            continue;

        // Same side. On a teamless server every entity resolves to the same team
        // id, so this skips everything -- which is the rule the option states.
        if ( team_check && entity.teammate )
            continue;

        vector3 world{};
        const char* key = "";
        if ( !resolve_aim_point( frame, entity, bone, mouse, world, key ) )
            continue;

        vector2 screen{};
        if ( !frame.world_to_screen_clamped( world, screen ) )
            continue;

        candidate_t candidate{};
        candidate.entity = &entity;
        candidate.world = world;
        candidate.screen = screen;
        candidate.bone_key = key;

        const float dx = screen.x - mouse.x;
        const float dy = screen.y - mouse.y;
        candidate.screen_distance = std::sqrt( dx * dx + dy * dy );

        if ( candidate.screen_distance > fov )
            continue;

        candidate.world_distance = have_local ? world.dist_to( local_position ) : 0.f;

        if ( have_local && candidate.world_distance > max_distance_studs )
            continue;

        // Line of sight to the exact bone being targeted.
        //
        // Tested after the cheap filters so the ray only runs for candidates that
        // already passed the FOV and distance gates. The ray is against a cached
        // box list rather than target memory, so it costs microseconds.
        //
        // When the geometry cache has not completed a pass, is_visible reports
        // blocked. With visible_only set that means no candidate is ever acquired
        // during the first half second, which is the safe direction: aiming
        // through a wall is worse than not aiming yet.
        if ( visible_only )
        {
            if ( !frame.has_camera )
                continue;

            // The target's own parts are excluded: a ray from the camera to a
            // bone would otherwise be stopped by that same body's torso.
            std::vector< std::uint64_t > own;
            own.reserve( entity.bones.size( ) );

            for ( const auto& b : entity.bones )
            {
                if ( b.primitive )
                    own.push_back( b.primitive );
            }

            ++last_candidates_seen;
            last_visibility_ran = true;

            if ( !visibility::is_visible( frame.camera_position, world, own ) )
                continue;

            ++last_candidates_visible;
        }

        candidate.health_ratio = health_ratio_of( entity );

        candidates.push_back( candidate );
    }

    if ( candidates.empty( ) )
    {
        sticky_target.clear( );
        return false;
    }

    const candidate_t* best = nullptr;

    // Sticky aim: if the previous target is still a candidate, keep it instead of
    // re-running the selection. Without this the cursor oscillates between two
    // entities whose distances are close, because the frame in which one wins
    // moves the cursor and changes the ranking for the next frame.
    if ( sticky_aim && !sticky_target.empty( ) )
    {
        for ( const auto& candidate : candidates )
        {
            if ( candidate.entity->name == sticky_target )
            {
                best = &candidate;
                break;
            }
        }
    }

    if ( !best )
    {
        switch ( mode )
        {
            case aim_mode_t::closest_to_player:
            {
                float best_distance = 3.4e38f;
                for ( const auto& candidate : candidates )
                {
                    if ( candidate.world_distance < best_distance )
                    {
                        best_distance = candidate.world_distance;
                        best = &candidate;
                    }
                }
                break;
            }

            case aim_mode_t::lowest_health:
            {
                float best_health = 2.f;
                for ( const auto& candidate : candidates )
                {
                    if ( candidate.health_ratio < best_health )
                    {
                        best_health = candidate.health_ratio;
                        best = &candidate;
                    }
                }
                break;
            }

            case aim_mode_t::closest_to_mouse:
            default:
            {
                float best_distance = 3.4e38f;
                for ( const auto& candidate : candidates )
                {
                    if ( candidate.screen_distance < best_distance )
                    {
                        best_distance = candidate.screen_distance;
                        best = &candidate;
                    }
                }
                break;
            }
        }
    }

    if ( !best )
    {
        sticky_target.clear( );
        return false;
    }

    sticky_target = best->entity->name;

    // Convert the chosen viewport point back to desktop coordinates. Smoothing
    // and the bone offset are applied in desktop space, where the cursor
    // actually lives.
    POINT destination{};
    if ( !viewport_to_screen( hwnd, best->screen, frame.dimensions, destination ) )
        return false;

    last_target = best->entity->name;
    last_fov_distance = best->screen_distance;
    last_had_target = true;

    const POINT current = mouse_point;

    if ( bone_offset != 1.f )
    {
        destination.x = current.x + static_cast< LONG >( std::lround( ( destination.x - current.x ) * bone_offset ) );
        destination.y = current.y + static_cast< LONG >( std::lround( ( destination.y - current.y ) * bone_offset ) );
    }

    // Straight to the bone when the caller asked for no smoothing at all.
    if ( smoothness <= minimum_smoothness )
        return send_mouse_move( current, destination, first_person );

    // Exponential approach, frame-rate independent: the fraction of the remaining
    // distance covered this frame depends on elapsed time, not on how many frames
    // happened to run.
    //
    // The parameter counts DOWN, not up: smoothness is the number of steps the
    // approach is spread over, so a small value is a hard snap and a large value
    // is a slow glide. The conversion is
    //
    //     rate  = steps_per_second / smoothness
    //     alpha = 1 - exp(-rate * delta)
    //
    // An earlier version fed smoothness straight into the exponent, which made
    // larger values faster -- the opposite of what the control says -- and capped
    // it at 30, where the remaining fraction per frame was still exp(-0.48), or
    // 62% of the distance. That is why even the maximum felt weak.
    static unsigned long long last_tick = 0;
    const unsigned long long now = GetTickCount64( );
    const float delta_seconds = last_tick == 0 ? 0.016f : static_cast< float >( now - last_tick ) / 1000.f;
    last_tick = now;

    const float clamped_delta = std::clamp( delta_seconds, 0.001f, 0.1f );

    // Steps per second at the reference setting. A smoothness of 1 moves at this
    // rate; larger values divide it, so the approach is spread over more steps.
    constexpr float reference_steps_per_second = 60.0f;

    const float rate = reference_steps_per_second / std::max( smoothness, minimum_smoothness );
    const float alpha = 1.f - std::exp( -rate * clamped_delta );

    POINT step{};
    step.x = current.x + static_cast< LONG >( std::lround( ( destination.x - current.x ) * alpha ) );
    step.y = current.y + static_cast< LONG >( std::lround( ( destination.y - current.y ) * alpha ) );

    // A step that rounds to zero distance never arrives: the remaining distance
    // stays above the threshold and the cursor sits one pixel short forever.
    // Closing the last pixel is what makes the lock feel solid rather than
    // almost-there.
    if ( step.x == current.x && step.y == current.y )
        step = destination;

    return send_mouse_move( current, step, first_person );
}

HWND aimbot_t::find_game_window( )
{
    return locate_game_window( );
}

bool aimbot_t::game_is_foreground( )
{
    const HWND game = locate_game_window( );
    if ( !game )
        return false;

    // The overlay is WS_EX_NOACTIVATE and never holds focus, so a simple
    // foreground comparison is enough: if the foreground window is not the game,
    // the user is looking at something else.
    //
    // The foreground window can be a child of the game -- the render surface
    // lives under a top-level frame -- so the comparison walks up rather than
    // testing equality. Without that, switching into a game that nests its
    // render window would be read as "left the game" and the overlay would
    // vanish while playing.
    HWND foreground = GetForegroundWindow();
    if ( !foreground )
        return false;

    HWND root = GetAncestor( foreground, GA_ROOT );

    // Either the foreground window or its top-level ancestor being the game
    // counts. Both are checked because the game window this function returns is
    // whichever the largest-visible-window rule picked, which may be either.
    return foreground == game || root == game || GetAncestor( game, GA_ROOT ) == root;
}
