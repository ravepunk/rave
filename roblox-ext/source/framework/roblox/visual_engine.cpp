#include "visual_engine.hpp"

#include <framework/globals.hpp>

visual_engine_t visual_engine_t::get( )
{
    if ( !g_memory.valid( ) )
        return visual_engine_t{};

    std::uint64_t pointer = 0;
    if ( !g_memory.try_read( g_memory.base + Offsets::VisualEngine::Pointer, pointer ) )
        return visual_engine_t{};

    return visual_engine_t( pointer );
}

bool visual_engine_t::valid_dimensions( ) const
{
    if ( !valid( ) )
        return false;

    vector2 dims{};
    return g_memory.try_read( address + Offsets::VisualEngine::Dimensions, dims ) && dims.x >= 1.f && dims.y >= 1.f;
}

bool visual_engine_t::frame_t::refresh( const visual_engine_t& engine )
{
    if ( !engine.valid( ) )
        return false;

    if ( !g_memory.try_read( engine.address + Offsets::VisualEngine::ViewMatrix, view_matrix ) )
        return false;

    if ( !g_memory.try_read( engine.address + Offsets::VisualEngine::Dimensions, dimensions ) )
        return false;

    if ( dimensions.x < 1.f || dimensions.y < 1.f )
        return false;

    // Camera position, read from the camera object.
    //
    // The earlier version derived this from the view matrix when the dump left
    // Camera::Position at 0. That derivation is wrong: measured against the local
    // HumanoidRootPart it lands 96.5 studs away, while reading the offset directly
    // gives 17.1. The error was invisible because the only consumer was a 2.5 stud
    // near-plane cull, where a 96 stud offset changes nothing that can be seen.
    //
    // The line-of-sight test depends on this point being right, which is how the
    // error surfaced.
    //
    // A failure to resolve the camera is not fatal to the frame: the view matrix
    // and dimensions are still good, so drawing continues with has_camera false.
    // Callers that need the camera check that flag.
    const auto state = game_state::read( );
    if ( !state.datamodel.valid( ) )
        return true;

    std::uint64_t workspace = 0;
    if ( !g_memory.try_read( state.datamodel.address + Offsets::DataModel::Workspace, workspace ) || !workspace )
        return true;

    std::uint64_t camera = 0;
    if ( !g_memory.try_read( workspace + Offsets::Workspace::CurrentCamera, camera ) || !camera )
        return true;

    has_camera = g_memory.try_read( camera + Offsets::Camera::Position, camera_position );
    return true;
}

bool visual_engine_t::world_to_screen( const vector3& pos, vector2& out ) const
{
    frame_t frame{};
    if ( !frame.refresh( *this ) )
        return false;

    return world_to_screen( pos, frame.view_matrix, frame.dimensions, out );
}

bool visual_engine_t::world_to_screen( const vector3& pos, const matrix4& view, const vector2& dims, vector2& out )
{
    const float w = pos.x * view.m[ 3 ][ 0 ] + pos.y * view.m[ 3 ][ 1 ] + pos.z * view.m[ 3 ][ 2 ] + view.m[ 3 ][ 3 ];
    if ( w < 0.1f )
        return false;

    const float x = pos.x * view.m[ 0 ][ 0 ] + pos.y * view.m[ 0 ][ 1 ] + pos.z * view.m[ 0 ][ 2 ] + view.m[ 0 ][ 3 ];
    const float y = pos.x * view.m[ 1 ][ 0 ] + pos.y * view.m[ 1 ][ 1 ] + pos.z * view.m[ 1 ][ 2 ] + view.m[ 1 ][ 3 ];

    const float half_x = dims.x * 0.5f;
    const float half_y = dims.y * 0.5f;

    out.x = half_x + ( x / w ) * half_x;
    out.y = half_y - ( y / w ) * half_y;

    return true;
}

bool visual_engine_t::world_to_screen_clamped( const vector3& pos, const matrix4& view, const vector2& dims, vector2& out )
{
    const float w_raw = pos.x * view.m[ 3 ][ 0 ] + pos.y * view.m[ 3 ][ 1 ] + pos.z * view.m[ 3 ][ 2 ] + view.m[ 3 ][ 3 ];

    // A point more than a half-turn behind the camera has no meaningful screen
    // position: clamping w would place it mirrored on the wrong side. Reject
    // only that case, not every point with a small positive w.
    if ( w_raw < -1.f )
        return false;

    const float w = w_raw < min_w ? min_w : w_raw;

    const float x = pos.x * view.m[ 0 ][ 0 ] + pos.y * view.m[ 0 ][ 1 ] + pos.z * view.m[ 0 ][ 2 ] + view.m[ 0 ][ 3 ];
    const float y = pos.x * view.m[ 1 ][ 0 ] + pos.y * view.m[ 1 ][ 1 ] + pos.z * view.m[ 1 ][ 2 ] + view.m[ 1 ][ 3 ];

    const float half_x = dims.x * 0.5f;
    const float half_y = dims.y * 0.5f;

    float sx = half_x + ( x / w ) * half_x;
    float sy = half_y - ( y / w ) * half_y;

    // The clamped divisor can still produce very large coordinates when the
    // numerator is far from the axis. Bounding them keeps the bounding box
    // finite instead of letting an off-screen corner dominate the rectangle.
    const float limit_x = dims.x * max_screen_ratio;
    const float limit_y = dims.y * max_screen_ratio;

    if ( sx < -limit_x ) sx = -limit_x;
    if ( sx > limit_x ) sx = limit_x;
    if ( sy < -limit_y ) sy = -limit_y;
    if ( sy > limit_y ) sy = limit_y;

    if ( sx != sx || sy != sy )  // NaN guard: a degenerate matrix must not poison the box
        return false;

    out.x = sx;
    out.y = sy;

    return true;
}
