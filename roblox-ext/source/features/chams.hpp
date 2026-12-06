#ifndef chams_hpp
#define chams_hpp

#include <cstdint>
#include <vector>

#include <imgui.h>

#include <framework/math.hpp>
#include <framework/roblox/visual_engine.hpp>

// Chams: the character drawn as filled body shapes instead of a box.
//
// This is an overlay implementation, so it projects each part's oriented
// bounding box and fills the resulting screen-space polygon. It is not a
// material or shader change in the game -- nothing is written to the target --
// which has two consequences worth stating plainly:
//
//   * There is no occlusion. The overlay has no depth buffer relative to the
//     game's, so a filled body is drawn over walls exactly as the box is. That
//     is the intended behaviour here, chosen deliberately.
//
//   * The filled shape is a slab per body part, not a silhouette of the mesh.
//     For a blocky character the two coincide; for a character wearing a
//     skinned accessory the cham covers the part's bounding box, which is
//     slightly larger than the visible mesh.
//
// The fill uses the convex hull of the eight projected corners rather than the
// corners in their natural order. In natural order the quad is a bow tie for
// any part seen at an angle, and ImGui's AddConvexPolyFilled would render it as
// a self-intersecting shape with visible crossing seams. The hull is computed
// with Andrew's monotone chain, which is exact for eight points.
struct chams_t
{
    // Shared screen-space renderer for the game view and the character preview.
    struct projected_part_t
    {
        ImVec2 corners[ 8 ];
        int count = 0;
        float depth = 0.0f;
        bool head = false;
    };
    void render_projected( ImDrawList* draw, std::vector< projected_part_t > parts ) const;

    bool enabled = false;

    // Filled body.
    bool fill = true;
    float fill_colour[ 4 ] = { 0.855f, 0.278f, 0.478f, 0.45f };

    // Outline around the filled shape.
    bool outline = true;
    float outline_colour[ 4 ] = { 0.0f, 0.0f, 0.0f, 1.0f };
    float outline_thickness = 1.5f;

    // Draw parts from back to front. Without sorting the torso can be painted
    // over the arms depending on the order the children happened to be walked,
    // which changes as the character turns.
    bool sort_by_depth = true;

    // Skip the head so the name and box stay readable over it.
    bool skip_head = false;

    // Diagonal scale applied to each part's box before projecting. A value of 1
    // uses the exact part size; slightly larger covers the gap between adjacent
    // parts so the body reads as one shape instead of loose slabs.
    float expand = 1.06f;

    [[nodiscard]] bool any_enabled( ) const noexcept
    {
        return enabled && ( fill || outline );
    }

    // Draws the chams for one entity. `entity` supplies the bones and their
    // primitives; the frame supplies the projection.
    //
    // Runs on the render thread and reads target memory, so it uses try_read
    // throughout and silently skips a part it cannot read.
    void render( const struct entity_t& entity, const visual_engine_t::frame_t& frame ) const;
};

inline chams_t chams{};

#endif  // chams_hpp

