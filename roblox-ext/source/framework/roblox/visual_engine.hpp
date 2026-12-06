#ifndef visual_engine_hpp
#define visual_engine_hpp

#include <cstdint>

#include <framework/math.hpp>
#include <utilities/utilities.hpp>

struct visual_engine_t : object_base_t
{
    using object_base_t::object_base_t;

    // Per-frame view state. Passed explicitly so the projection never depends on
    // a shared global that another thread may be writing.
    struct frame_t
    {
        matrix4 view_matrix{};
        vector2 dimensions{};
        vector3 camera_position{};
        bool has_camera = false;

        // Reads the engine's current view matrix and viewport.
        [[nodiscard]] bool refresh( const visual_engine_t& engine );

        [[nodiscard]] bool world_to_screen( const vector3& pos, vector2& out ) const
        {
            return visual_engine_t::world_to_screen( pos, view_matrix, dimensions, out );
        }

        // Used for the corners of a part's bounding box.
        [[nodiscard]] bool world_to_screen_clamped( const vector3& pos, vector2& out ) const
        {
            return visual_engine_t::world_to_screen_clamped( pos, view_matrix, dimensions, out );
        }
    };

    [[nodiscard]] static visual_engine_t get( );

    [[nodiscard]] bool valid_dimensions( ) const;

    // Kept for callers that already hold a consistent frame; the two-argument
    // overload below is what the renderer uses.
    [[nodiscard]] bool world_to_screen( const vector3& pos, vector2& out ) const;

    [[nodiscard]] static bool world_to_screen( const vector3& pos, const matrix4& view, const vector2& dims, vector2& out );

    // Projection for bounding-box corners. A part that straddles the near plane
    // has some corners behind the camera; rejecting those throws away the whole
    // part, and rejecting every part hides an entity that is plainly on screen.
    // This variant clamps the perspective divisor instead, which keeps the
    // projection continuous and bounds the resulting screen coordinates, so a
    // partially visible part still contributes to the box. It fails only when
    // the point is genuinely behind the camera and outside the view frustum
    // horizontally, where no clamped value is meaningful.
    [[nodiscard]] static bool world_to_screen_clamped( const vector3& pos, const matrix4& view, const vector2& dims, vector2& out );

    // Clamp applied to the perspective divisor before dividing. Chosen so the
    // largest on-screen coordinate stays within a few thousand pixels for the
    // typical near-plane overshoot; a smaller value would push the projected
    // point off the drawable surface and a larger one would lose the box.
    static constexpr float min_w = 0.05f;
    static constexpr float max_screen_ratio = 16.f;
};

#endif  // visual_engine_hpp
