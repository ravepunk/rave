#include "visuals.hpp"

#include <Windows.h>

#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>

#include <framework/entities/entities.hpp>
#include <framework/roblox/visibility.hpp>
#include <framework/roblox/visual_engine.hpp>
#include <features/aimbot.hpp>
#include <features/chams.hpp>

#undef max
#undef min

namespace
{
    constexpr ImU32 box_outline = IM_COL32( 0, 0, 0, 255 );
    constexpr ImU32 box_fill = IM_COL32( 255, 255, 255, 255 );
    constexpr ImU32 health_fill = IM_COL32( 255, 255, 255, 255 );
    constexpr ImU32 text_fill = IM_COL32( 255, 255, 255, 255 );
    constexpr ImU32 text_outline = IM_COL32( 0, 0, 0, 255 );
    constexpr ImU32 snap_fill = IM_COL32( 255, 255, 255, 255 );
    constexpr ImU32 snap_outline = IM_COL32( 0, 0, 0, 255 );

    constexpr float studs_to_meters = 0.28f;
    constexpr float near_cull_studs = 2.5f;

    [[nodiscard]] ImU32 to_u32( const float rgba[ 4 ] )
    {
        return IM_COL32(
            static_cast< int >( std::clamp( rgba[ 0 ], 0.0f, 1.0f ) * 255.0f ),
            static_cast< int >( std::clamp( rgba[ 1 ], 0.0f, 1.0f ) * 255.0f ),
            static_cast< int >( std::clamp( rgba[ 2 ], 0.0f, 1.0f ) * 255.0f ),
            static_cast< int >( std::clamp( rgba[ 3 ], 0.0f, 1.0f ) * 255.0f ) );
    }

    // Element colours follow the visibility state when that feature is on.
    //
    // The geometry cache may not have completed a pass, in which case every test
    // reports blocked; painting the whole screen red would be a lie about what is
    // known, so the cache being empty falls back to the single-colour behaviour.
    [[nodiscard]] bool visibility_known( )
    {
        return visuals.visible_check && visibility::box_count( ) > 0;
    }

    [[nodiscard]] ImU32 element_colour( bool visible, const float visible_rgba[ 4 ], ImU32 fallback )
    {
        if ( !visibility_known( ) )
            return fallback;

        return to_u32( visible ? visible_rgba : visuals.occluded_colour );
    }

    void draw_outlined_text( ImDrawList* draw, const char* text, const ImVec2& pos )
    {
        draw->AddText( ImVec2( pos.x + 1.f, pos.y ), text_outline, text );
        draw->AddText( ImVec2( pos.x - 1.f, pos.y ), text_outline, text );
        draw->AddText( ImVec2( pos.x, pos.y + 1.f ), text_outline, text );
        draw->AddText( ImVec2( pos.x, pos.y - 1.f ), text_outline, text );
        draw->AddText( pos, text_fill, text );
    }

    void draw_centered_text( ImDrawList* draw, const char* text, float center_x, float y )
    {
        const ImVec2 size = ImGui::CalcTextSize( text );
        draw_outlined_text( draw, text, ImVec2( center_x - size.x * 0.5f, y ) );
    }

    // Live cursor position in desktop coordinates.
    //
    // ImGui::GetMousePos() is unusable here: with the menu closed the overlay is
    // WS_EX_TRANSPARENT | WS_EX_NOACTIVATE and receives no WM_MOUSEMOVE, so
    // ImGui's cached MousePos never updates. GetCursorPos always reflects the
    // real cursor, which is what the FOV circle and the snap origin need.
    [[nodiscard]] ImVec2 live_cursor( )
    {
        POINT point{};
        if ( !GetCursorPos( &point ) )
            return ImVec2( 0.f, 0.f );

        return ImVec2( static_cast< float >( point.x ), static_cast< float >( point.y ) );
    }

    [[nodiscard]] bool resolve_local_position( const std::vector< entity_t >& snapshot, vector3& out )    {
        for ( const auto& entity : snapshot )
        {
            if ( !entity.self )
                continue;

            // Prefer the root, then the head, then any part. All three read the
            // same primitive layout, so the order only affects which body point
            // the distance is measured from.
            constexpr const char* preferred[] = { "HumanoidRootPart", "Head" };

            for ( const char* key : preferred )
            {
                for ( const auto& bone : entity.bones )
                {
                    if ( bone.key == key && bone.primitive )
                    {
                        if ( g_memory.try_read( bone.primitive + Offsets::Primitive::Position, out ) )
                            return true;
                    }
                }
            }

            for ( const auto& bone : entity.bones )
            {
                if ( bone.primitive && g_memory.try_read( bone.primitive + Offsets::Primitive::Position, out ) )
                    return true;
            }
        }

        return false;
    }
}  // namespace

bool visuals_t::calculate_esp( const entity_t& entity, esp_info_t& out ) const
{
    bool any = false;
    vector3 sum{};
    int prim_count = 0;

    out = esp_info_t{};

    for ( const auto& bone : entity.bones )
    {
        if ( !bone.primitive )
            continue;

        primitive_t prim{};
        if ( !g_memory.try_read( bone.primitive + Offsets::Primitive::Rotation, prim ) )
            continue;

        const vector3 half = prim.size / 2.f;

        sum += prim.position;
        ++prim_count;

        if ( bone.key == "HumanoidRootPart" )
        {
            out.root = prim.position;
            out.has_root = true;
        }
        else if ( bone.key == "Head" )
        {
            out.head = prim.position;
            out.has_head = true;
        }

        vector2 corners[ 8 ];
        int count = 0;

        // Clamped projection: a part straddling the near plane has corners behind
        // the camera, and rejecting those discarded the whole part. A character
        // standing close enough for every part to straddle the plane would
        // disappear entirely while plainly visible on screen.
        for ( int x = -1; x <= 1; x += 2 )
        {
            for ( int y = -1; y <= 1; y += 2 )
            {
                for ( int z = -1; z <= 1; z += 2 )
                {
                    const vector3 local{ half.x * static_cast< float >( x ), half.y * static_cast< float >( y ), half.z * static_cast< float >( z ) };
                    const vector3 world = prim.position + prim.rotation.transform( local );

                    vector2 projected{};
                    if ( !frame.world_to_screen_clamped( world, projected ) )
                        continue;

                    corners[ count ] = projected;
                    ++count;
                }
            }
        }

        // Fewer than two corners gives no rectangle at all; one corner is a
        // degenerate box, not a visible part.
        if ( count < 2 )
            continue;

        any = true;

        for ( int i = 0; i < count; ++i )
        {
            const auto& corner = corners[ i ];
            out.box.Min.x = std::min( out.box.Min.x, corner.x );
            out.box.Min.y = std::min( out.box.Min.y, corner.y );
            out.box.Max.x = std::max( out.box.Max.x, corner.x );
            out.box.Max.y = std::max( out.box.Max.y, corner.y );
        }
    }

    if ( prim_count > 0 )
        out.center = sum / static_cast< float >( prim_count );

    // Line of sight, tested from the camera to the aim point.
    //
    // Prefers the head then the root, because those are the points the aimbot
    // targets and the box is derived from the whole body. Testing the centre of a
    // crouching character can be blocked by cover that its head clears.
    //
    // When the geometry cache has not completed a pass, is_visible reports false.
    // The caller distinguishes that from real occlusion through box_count, so an
    // empty cache does not paint every entity as hidden.
    if ( visuals.visible_check && frame.has_camera )
    {
        vector3 aim_point = out.has_head ? out.head : ( out.has_root ? out.root : out.center );

        // The entity's own primitives are excluded, or the ray from the camera
        // would strike the body it is aimed at and every entity would read as
        // occluded.
        std::vector< std::uint64_t > own;
        own.reserve( entity.bones.size( ) );

        for ( const auto& bone : entity.bones )
        {
            if ( bone.primitive )
                own.push_back( bone.primitive );
        }

        out.visible = visibility::is_visible( frame.camera_position, aim_point, own );
    }

    return any && prim_count > 0 && out.box.Max.x > out.box.Min.x && out.box.Max.y > out.box.Min.y;
}

void visuals_t::draw_aim_overlay( ImDrawList* draw ) const
{
    if ( !draw )
        return;

    constexpr ImU32 fov_color = IM_COL32( 255, 255, 255, 90 );
    constexpr ImU32 target_color = IM_COL32( 255, 64, 64, 255 );
    constexpr ImU32 target_outline = IM_COL32( 0, 0, 0, 255 );

    if ( aimbot.draw_fov_circle )
    {
        // Drawn at the live cursor. The aimbot measures its gate in the client's
        // viewport space; both spaces are in physical pixels and the projection
        // is uniform, so the radius is the same in each.
        draw->AddCircle( live_cursor( ), aimbot.fov, fov_color, 64, 1.f );
    }

    if ( !aimbot.draw_target_marker || !aimbot.last_had_target )
        return;

    // Outline the entity the aimbot is holding. The snapshot is walked again
    // rather than cached: the aimbot already released its copy, and a name match
    // is exact enough for a visual indicator.
    const std::vector< entity_t > snapshot = cache::get_snapshot( );

    for ( const auto& entity : snapshot )
    {
        if ( entity.self || entity.name != aimbot.last_target )
            continue;

        esp_info_t info{};
        if ( !calculate_esp( entity, info ) )
            continue;

        draw->AddRect( info.box.Min, info.box.Max, target_outline, 0.f, 0, 4.f );
        draw->AddRect( info.box.Min, info.box.Max, target_color, 0.f, 0, 2.f );
        break;
    }
}

void visuals_t::draw_box( ImDrawList* draw, const ImRect& bb, bool visible ) const
{
    if ( box_style == box_style_t::corner )
        draw_corner_box( draw, bb, visible );
    else
        draw_full_box( draw, bb, visible );
}

void visuals_t::draw_full_box( ImDrawList* draw, const ImRect& bb, bool visible ) const
{
    const ImU32 outline = element_colour( visible, visible_colour, box_outline );
    const ImU32 fill = element_colour( visible, visible_colour, box_fill );

    draw->AddRect( bb.Min, bb.Max, box_outline, 0.f, 0, 3.f );
    draw->AddRect( bb.Min, bb.Max, fill, 0.f, 0, 1.f );

    // The dark backing stays black so the coloured line reads against any
    // background; only the inner stroke takes the state colour.
    (void)outline;
}

void visuals_t::draw_corner_box( ImDrawList* draw, const ImRect& bb, bool visible ) const
{
    const float w = bb.Max.x - bb.Min.x;
    const float h = bb.Max.y - bb.Min.y;
    if ( w <= 0.f || h <= 0.f )
        return;

    const ImU32 state_colour = element_colour( visible, visible_colour, box_fill );

    const float len_x = std::clamp( w * 0.25f, 4.f, 32.f );
    const float len_y = std::clamp( h * 0.25f, 4.f, 32.f );

    const ImVec2 tl{ bb.Min.x, bb.Min.y };
    const ImVec2 tr{ bb.Max.x, bb.Min.y };
    const ImVec2 bl{ bb.Min.x, bb.Max.y };
    const ImVec2 br{ bb.Max.x, bb.Max.y };

    for ( int pass = 0; pass < 2; ++pass )
    {
        const ImU32 col = pass == 0 ? box_outline : state_colour;
        const float thickness = pass == 0 ? 3.f : 1.f;

        draw->AddLine( tl, ImVec2( tl.x + len_x, tl.y ), col, thickness );
        draw->AddLine( tl, ImVec2( tl.x, tl.y + len_y ), col, thickness );

        draw->AddLine( tr, ImVec2( tr.x - len_x, tr.y ), col, thickness );
        draw->AddLine( tr, ImVec2( tr.x, tr.y + len_y ), col, thickness );

        draw->AddLine( bl, ImVec2( bl.x + len_x, bl.y ), col, thickness );
        draw->AddLine( bl, ImVec2( bl.x, bl.y - len_y ), col, thickness );

        draw->AddLine( br, ImVec2( br.x - len_x, br.y ), col, thickness );
        draw->AddLine( br, ImVec2( br.x, br.y - len_y ), col, thickness );
    }
}

void visuals_t::draw_health_bar( ImDrawList* draw, const ImRect& bb, const entity_t& entity ) const
{
    if ( !entity.humanoid )
        return;

    float health = 0.f;
    float max_health = 0.f;
    if ( !g_memory.try_read( entity.humanoid + Offsets::Humanoid::Health, health ) )
        return;
    if ( !g_memory.try_read( entity.humanoid + Offsets::Humanoid::MaxHealth, max_health ) )
        return;

    if ( max_health <= 0.f )
        return;

    const float ratio = std::clamp( health / max_health, 0.f, 1.f );
    const float filled = std::floor( ( bb.Max.y - bb.Min.y ) * ratio );
    if ( filled < 1.f )
        return;

    draw->AddRect( ImVec2( bb.Min.x - 5.f, bb.Min.y - 1.f ), ImVec2( bb.Min.x - 2.f, bb.Max.y + 1.f ), box_outline );
    draw->AddRectFilled( ImVec2( bb.Min.x - 4.f, bb.Max.y - filled ), ImVec2( bb.Min.x - 3.f, bb.Max.y ), health_fill );
}

void visuals_t::draw_name( ImDrawList* draw, const ImRect& bb, const entity_t& entity ) const
{
    if ( entity.name.empty( ) )
        return;

    const float center_x = ( bb.Min.x + bb.Max.x ) * 0.5f;
    const ImVec2 size = ImGui::CalcTextSize( entity.name.c_str( ) );
    draw_centered_text( draw, entity.name.c_str( ), center_x, bb.Min.y - size.y - 2.f );
}

void visuals_t::draw_distance( ImDrawList* draw, const ImRect& bb, float distance_m ) const
{
    char buffer[ 32 ];
    if ( distance_m < 10.f )
        std::snprintf( buffer, sizeof( buffer ), "%.1fm", distance_m );
    else
        std::snprintf( buffer, sizeof( buffer ), "%.0fm", distance_m );

    const float center_x = ( bb.Min.x + bb.Max.x ) * 0.5f;
    draw_centered_text( draw, buffer, center_x, bb.Max.y + 2.f );
}

void visuals_t::draw_snap_line( ImDrawList* draw, const ImRect& bb, const ImVec2& origin ) const
{
    const ImVec2 dest{ ( bb.Min.x + bb.Max.x ) * 0.5f, bb.Max.y };
    draw->AddLine( origin, dest, snap_outline, 3.f );
    draw->AddLine( origin, dest, snap_fill, 1.f );
}

ImVec2 visuals_t::resolve_snap_origin( ) const noexcept
{
    switch ( snap_origin )
    {
        case snap_origin_t::mouse:
            return live_cursor( );
        case snap_origin_t::bottom:
            return ImVec2( frame.dimensions.x * 0.5f, frame.dimensions.y );
        case snap_origin_t::top:
        default:
            return ImVec2( frame.dimensions.x * 0.5f, 0.f );
    }
}

void visuals_t::render( const visual_engine_t::frame_t& current_frame, bool frame_valid )
{
    frame = current_frame;

    if ( !frame_valid )
        return;

    if ( !any_enabled( ) )
        return;

    const std::vector< entity_t > snapshot = cache::get_snapshot( );
    if ( snapshot.empty( ) )
        return;

    const bool want_distance = distance;
    const bool want_snap = snap_lines;

    vector3 local_pos{};
    const bool has_local = !want_distance || resolve_local_position( snapshot, local_pos );

    const ImVec2 snap_from = want_snap ? resolve_snap_origin( ) : ImVec2( 0.f, 0.f );

    ImDrawList* draw = ImGui::GetBackgroundDrawList( );
    if ( !draw )
        return;

    for ( const auto& entity : snapshot )
    {
        if ( !self && entity.self )
            continue;

        // Dead characters keep their model for a moment. Drawing over a corpse is
        // noise, and the check is gated on health_valid so an unreadable humanoid
        // is not mistaken for a dead one.
        if ( ignore_dead && entity.health_valid && entity.dead )
            continue;

        // Same side. On a teamless server every entity resolves to the same team
        // id, so this hides everything -- which is what the option states.
        if ( team_check && entity.teammate )
            continue;

        esp_info_t info{};
        if ( !calculate_esp( entity, info ) )
            continue;

        info.box.Min.x = std::floor( info.box.Min.x );
        info.box.Min.y = std::floor( info.box.Min.y );
        info.box.Max.x = std::floor( info.box.Max.x );
        info.box.Max.y = std::floor( info.box.Max.y );

        if ( frame.has_camera && info.center.dist_to( frame.camera_position ) < near_cull_studs )
            continue;

        // Drop occluded entities entirely when the user asked for visible-only.
        //
        // Gated on visibility_known(): with no geometry cached every test reports
        // blocked, and hiding the whole screen because the cache is still warming
        // up would look like the ESP broke.
        if ( visible_only && visibility_known( ) && !info.visible )
            continue;

        float meters_dist = 0.f;
        bool has_dist = false;

        if ( want_distance && has_local )
        {
            float studs = info.has_root ? info.root.dist_to( local_pos ) : info.center.dist_to( local_pos );
            if ( studs < 0.1f && info.has_head )
                studs = info.head.dist_to( local_pos );

            meters_dist = studs * studs_to_meters;

            if ( meters_dist > max_distance )
                continue;

            has_dist = true;
        }

        // Chams first, so the box, name and health bar read on top of the filled
        // body rather than being buried under it.
        if ( chams.any_enabled( ) )
            chams.render( entity, frame );

        if ( boxes )
            draw_box( draw, info.box, info.visible );

        if ( health_bar )
            draw_health_bar( draw, info.box, entity );

        if ( names )
            draw_name( draw, info.box, entity );

        if ( has_dist )
            draw_distance( draw, info.box, meters_dist );

        if ( want_snap )
            draw_snap_line( draw, info.box, snap_from );
    }
}
