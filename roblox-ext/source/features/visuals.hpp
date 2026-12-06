#ifndef visuals_hpp
#define visuals_hpp

#include <cfloat>

#include <framework/entities/entities.hpp>
#include <framework/globals.hpp>
#include <framework/roblox/visual_engine.hpp>
#include <features/chams.hpp>
#include <imgui_internal.h>

enum class snap_origin_t : int
{
    mouse = 0,
    bottom,
    top
};

enum class box_style_t : int
{
    full = 0,
    corner
};

struct esp_info_t
{
    ImRect box{ FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX };
    vector3 center{};
    vector3 root{};
    vector3 head{};
    bool has_root = false;
    bool has_head = false;

    // Result of the line-of-sight test against the world's collision geometry.
    // False when something solid sits between the camera and the aim point.
    bool visible = true;
};

struct visuals_t
{
    bool self = false;
    bool names = true;
    bool boxes = true;
    bool health_bar = true;
    bool distance = true;
    bool snap_lines = false;

    // Draw in two colours: one for an entity with clear line of sight, one for an
    // entity behind cover. Requires the geometry cache to have completed a pass;
    // until then everything is treated as visible, which is the same as the
    // single-colour behaviour.
    bool visible_check = false;
    float visible_colour[ 4 ] = { 0.20f, 0.90f, 0.30f, 1.0f };
    float occluded_colour[ 4 ] = { 0.90f, 0.25f, 0.25f, 1.0f };

    // Hide entities with no line of sight entirely, instead of colouring them.
    bool visible_only = false;

    // Hide entities whose Humanoid reports zero health. A dead character keeps its
    // model for a moment and drawing a box over a corpse is noise.
    bool ignore_dead = false;

    // Hide entities on the same side as the local player. Off by default: on a
    // free-for-all server the whole server is one side, so enabling it hides every
    // player. See the note in aimbot.hpp.
    bool team_check = false;

    snap_origin_t snap_origin = snap_origin_t::bottom;

    box_style_t box_style = box_style_t::full;

    float max_distance = 500.f;

    // View state for the frame currently being drawn. Owned by the render
    // thread; written once per frame before any entity is processed.
    visual_engine_t::frame_t frame{};

    [[nodiscard]] bool any_enabled( ) const noexcept
    {
        return boxes || health_bar || names || distance || snap_lines || chams.any_enabled( );
    }

    [[nodiscard]] bool calculate_esp( const entity_t& entity, esp_info_t& out ) const;

    // frame_valid false means the view state could not be read this frame. The
    // ESP is skipped entirely rather than projected through a stale matrix.
    void render( const visual_engine_t::frame_t& current_frame, bool frame_valid );

    // Aim overlay: the FOV gate circle at the cursor and an outline around the
    // entity the aimbot currently holds. Header included so the overlay can call
    // this without pulling the aimbot in itself.
    void draw_aim_overlay( ImDrawList* draw ) const;

    // --- element drawing ---------------------------------------------------
    //
    // Public so the ESP preview can call them. The preview exists to show what the
    // overlay will look like, and it can only be trusted if it goes through these
    // functions rather than through a second implementation that would drift from
    // them.
    //
    // Each takes an already-projected rectangle, so a caller supplies the geometry
    // and these supply the appearance.
    void draw_box( ImDrawList* draw, const ImRect& bb, bool visible ) const;
    void draw_health_bar( ImDrawList* draw, const ImRect& bb, const entity_t& entity ) const;
    void draw_name( ImDrawList* draw, const ImRect& bb, const entity_t& entity ) const;
    void draw_distance( ImDrawList* draw, const ImRect& bb, float distance_m ) const;
    void draw_snap_line( ImDrawList* draw, const ImRect& bb, const ImVec2& origin ) const;

private:
    void draw_full_box( ImDrawList* draw, const ImRect& bb, bool visible ) const;
    void draw_corner_box( ImDrawList* draw, const ImRect& bb, bool visible ) const;

    [[nodiscard]] ImVec2 resolve_snap_origin( ) const noexcept;
};

inline visuals_t visuals{};

#endif  // visuals_hpp
