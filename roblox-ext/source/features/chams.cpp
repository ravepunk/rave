#include "chams.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include <framework/entities/entities.hpp>
#include <framework/offsets.hpp>
#include <utilities/utilities.hpp>

namespace
{
    using part_t = chams_t::projected_part_t;

    // Convex hull of up to eight points, Andrew's monotone chain.
    //
    // Returns the hull in counter-clockwise order with the first point repeated
    // at the end removed. ImGui's AddConvexPolyFilled requires a convex, ordered
    // polygon; feeding it the raw corner order produces self-intersection
    // artefacts on any part seen at an angle.
    [[nodiscard]] int convex_hull( ImVec2* points, int count, ImVec2* out )
    {
        if ( count < 3 )
        {
            for ( int i = 0; i < count; ++i )
                out[ i ] = points[ i ];

            return count;
        }

        std::sort( points, points + count, []( const ImVec2& a, const ImVec2& b )
                   { return a.x < b.x || ( a.x == b.x && a.y < b.y ); } );

        // Twice the signed area of the triangle abc. Positive means a left turn.
        const auto cross = []( const ImVec2& o, const ImVec2& a, const ImVec2& b )
        {
            return ( a.x - o.x ) * ( b.y - o.y ) - ( a.y - o.y ) * ( b.x - o.x );
        };

        ImVec2 hull[ 16 ];
        int k = 0;

        // Lower hull.
        for ( int i = 0; i < count; ++i )
        {
            while ( k >= 2 && cross( hull[ k - 2 ], hull[ k - 1 ], points[ i ] ) <= 0.0f )
                --k;

            hull[ k++ ] = points[ i ];
        }

        // Upper hull.
        for ( int i = count - 2, lower = k + 1; i >= 0; --i )
        {
            while ( k >= lower && cross( hull[ k - 2 ], hull[ k - 1 ], points[ i ] ) <= 0.0f )
                --k;

            hull[ k++ ] = points[ i ];
        }

        // The last point equals the first by construction; drop it.
        const int hull_count = k - 1;

        for ( int i = 0; i < hull_count; ++i )
            out[ i ] = hull[ i ];

        return hull_count;
    }

    [[nodiscard]] ImU32 to_u32( const float rgba[ 4 ] )
    {
        return IM_COL32(
            static_cast< int >( std::clamp( rgba[ 0 ], 0.0f, 1.0f ) * 255.0f ),
            static_cast< int >( std::clamp( rgba[ 1 ], 0.0f, 1.0f ) * 255.0f ),
            static_cast< int >( std::clamp( rgba[ 2 ], 0.0f, 1.0f ) * 255.0f ),
            static_cast< int >( std::clamp( rgba[ 3 ], 0.0f, 1.0f ) * 255.0f ) );
    }
}  // namespace

void chams_t::render( const entity_t& entity, const visual_engine_t::frame_t& frame ) const
{
    if ( !any_enabled( ) )
        return;

    ImDrawList* draw = ImGui::GetBackgroundDrawList( );
    if ( !draw )
        return;

    std::vector< part_t > parts;
    parts.reserve( entity.bones.size( ) );

    for ( const auto& bone : entity.bones )
    {
        if ( !bone.primitive )
            continue;

        if ( skip_head && bone.key == "Head" )
            continue;

        primitive_t prim{};
        if ( !g_memory.try_read( bone.primitive + Offsets::Primitive::Rotation, prim ) )
            continue;

        const vector3 half = ( prim.size * 0.5f ) * expand;

        // A part with a degenerate size is a marker or an attachment, not body
        // geometry. Filling it would draw a point-sized blob.
        if ( half.x <= 0.0f && half.y <= 0.0f && half.z <= 0.0f )
            continue;

        part_t part{};

        for ( int x = -1; x <= 1; x += 2 )
        {
            for ( int y = -1; y <= 1; y += 2 )
            {
                for ( int z = -1; z <= 1; z += 2 )
                {
                    const vector3 local{
                        half.x * static_cast< float >( x ),
                        half.y * static_cast< float >( y ),
                        half.z * static_cast< float >( z ),
                    };

                    const vector3 world = prim.position + prim.rotation.transform( local );

                    vector2 projected{};
                    if ( !frame.world_to_screen_clamped( world, projected ) )
                        continue;

                    part.corners[ part.count++ ] = ImVec2( projected.x, projected.y );
                }
            }
        }

        // Fewer than three corners is not an area. A part straddling the near
        // plane can end up with two corners clamped to the same place, which
        // would draw a line rather than a shape.
        if ( part.count < 3 )
            continue;

        // Depth for the sort: distance from the camera to the part centre. The
        // camera position is available on the frame; without it the order falls
        // back to the bone list, which is what the ESP already does.
        if ( frame.has_camera )
            part.depth = frame.camera_position.dist_to( prim.position );

        parts.push_back( part );
    }

    render_projected( draw, std::move( parts ) );
}

void chams_t::render_projected( ImDrawList* draw, std::vector< projected_part_t > parts ) const
{
    if ( !any_enabled( ) || !draw || parts.empty( ) )
        return;
    if ( parts.empty( ) )
        return;

    if ( sort_by_depth )
    {
        // Farthest first, so nearer parts paint over them.
        std::sort( parts.begin( ), parts.end( ), []( const part_t& a, const part_t& b ) { return a.depth > b.depth; } );
    }

    // Read once outside the loop: the colours are edited from the menu thread
    // while this runs, and re-reading per part would let a single frame use two
    // different colours.
    const ImU32 fill_rgba = to_u32( fill_colour );
    const ImU32 outline_rgba = to_u32( outline_colour );

    for ( const auto& part : parts )
    {
        if ( skip_head && part.head )
            continue;

        // The hull is built from a mutable copy: convex_hull sorts in place.
        ImVec2 points[ 8 ];
        for ( int i = 0; i < part.count; ++i )
            points[ i ] = part.corners[ i ];

        ImVec2 hull[ 16 ];
        const int hull_count = convex_hull( points, part.count, hull );

        if ( hull_count < 3 )
            continue;

        if ( fill )
            draw->AddConvexPolyFilled( hull, hull_count, fill_rgba );

        if ( outline && outline_thickness > 0.0f )
            draw->AddPolyline( hull, hull_count, outline_rgba, ImDrawFlags_Closed, outline_thickness );
    }
}


