#include "preview.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#undef min
#undef max

namespace
{
    struct part_t
    {
        primitive_t primitive;
        bool head = false;
    };

    bool sane( const primitive_t& primitive )
    {
        const float values[] = { primitive.position.x, primitive.position.y, primitive.position.z,
                                 primitive.size.x, primitive.size.y, primitive.size.z };
        for ( const float value : values )
            if ( !std::isfinite( value ) || std::fabs( value ) > 100000.0f )
                return false;
        for ( const auto& row : primitive.rotation.m )
            for ( const float value : row )
                if ( !std::isfinite( value ) )
                    return false;
        return primitive.size.x > 0 && primitive.size.y > 0 && primitive.size.z > 0;
    }
    vector3 view_point( const vector3& p )
    {
        constexpr float yaw = -0.24f;
        constexpr float pitch = 0.08f;
        const float x = p.x * std::cos( yaw ) + p.z * std::sin( yaw );
        const float z = -p.x * std::sin( yaw ) + p.z * std::cos( yaw );
        return { x, p.y * std::cos( pitch ) - z * std::sin( pitch ),
                 p.y * std::sin( pitch ) + z * std::cos( pitch ) };
    }

    struct face_t
    {
        std::array< vector3, 4 > points;
        float depth = 0.0f;
        ImU32 colour = 0;
    };
}

void preview_t::render( const visuals_t& style )
{
    if ( !enabled )
        return;

    ImGui::SetNextWindowPos( ImVec2( 60.0f, 120.0f ), ImGuiCond_FirstUseEver );
    ImGui::SetNextWindowSize( ImVec2( 300.0f, 420.0f ), ImGuiCond_FirstUseEver );
    ImGui::SetNextWindowSizeConstraints( ImVec2( 180.0f, 240.0f ), ImVec2( FLT_MAX, FLT_MAX ) );
    ImGui::SetNextWindowBgAlpha( 0.98f );
    if ( !ImGui::Begin( "ESP preview", &enabled, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse ) )
    {
        ImGui::End( );
        return;
    }

    const ImVec2 origin = ImGui::GetCursorScreenPos( );
    const ImVec2 area = ImGui::GetContentRegionAvail( );
    if ( area.x < 40.0f || area.y < 40.0f )
    {
        ImGui::End( );
        return;
    }

    const auto entities = cache::get_snapshot( );
    const auto local = std::find_if( entities.begin( ), entities.end( ), []( const entity_t& entity ) { return entity.self; } );
    std::vector< part_t > character;
    primitive_t anchor{};
    bool have_anchor = false;
    if ( local != entities.end( ) )
    {
        character.reserve( local->bones.size( ) );
        for ( const auto& bone : local->bones )
        {
            primitive_t primitive{};
            if ( !bone.primitive || !g_memory.try_read( bone.primitive + Offsets::Primitive::Rotation, primitive ) || !sane( primitive ) )
                continue;
            if ( !have_anchor || bone.key == "HumanoidRootPart" )
            {
                anchor = primitive;
                have_anchor = true;
            }
            // The root is an invisible reference part, not the avatar's torso.
            if ( bone.key != "HumanoidRootPart" )
                character.push_back( { primitive, bone.key == "Head" } );
        }
    }
    if ( character.empty( ) )
    {
        ImGui::TextDisabled( "Waiting for your character" );
        ImGui::End( );
        return;
    }

    // Recenter and remove the root's world rotation, retaining the avatar's
    // proportions, part rotations and current pose as it moves in the game.
    const auto local_view = [&]( const vector3& world ) {
        const vector3 p = world - anchor.position;
        const auto& r = anchor.rotation.m;
        return view_point( { p.x*r[0][0] + p.y*r[1][0] + p.z*r[2][0],
                             p.x*r[0][1] + p.y*r[1][1] + p.z*r[2][1],
                             p.x*r[0][2] + p.y*r[1][2] + p.z*r[2][2] } );
    };
    std::vector< face_t > faces;
    faces.reserve( character.size( ) * 6 );
    std::vector< chams_t::projected_part_t > projected_parts;
    ImRect bounds{ FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX };
    constexpr int indices[ 6 ][ 4 ] = {
        { 0, 1, 3, 2 }, { 4, 6, 7, 5 }, { 0, 4, 5, 1 },
        { 2, 3, 7, 6 }, { 0, 2, 6, 4 }, { 1, 5, 7, 3 },
    };
    constexpr ImU32 shades[] = {
        IM_COL32( 174, 179, 187, 255 ), IM_COL32( 127, 134, 145, 255 ),
        IM_COL32( 132, 139, 150, 255 ), IM_COL32( 203, 207, 214, 255 ),
        IM_COL32( 148, 155, 166, 255 ), IM_COL32( 161, 168, 178, 255 ),
    };

    for ( const auto& part : character )
    {
        std::array< vector3, 8 > corners;
        chams_t::projected_part_t projected{};
        projected.head = part.head;
        projected.count = 8;
        for ( int i = 0; i < 8; ++i )
        {
            const vector3 offset{
                ( i & 1 ? 1.0f : -1.0f ) * part.primitive.size.x * 0.5f,
                ( i & 2 ? 1.0f : -1.0f ) * part.primitive.size.y * 0.5f,
                ( i & 4 ? 1.0f : -1.0f ) * part.primitive.size.z * 0.5f };
            corners[ i ] = local_view( part.primitive.position + part.primitive.rotation.transform( offset ) );
            const vector3 expanded = local_view( part.primitive.position + part.primitive.rotation.transform( offset * chams.expand ) );
            projected.corners[ i ] = ImVec2( expanded.x, expanded.y );
            projected.depth += expanded.z * 0.125f;
            bounds.Min.x = std::min( bounds.Min.x, corners[ i ].x );
            bounds.Min.y = std::min( bounds.Min.y, corners[ i ].y );
            bounds.Max.x = std::max( bounds.Max.x, corners[ i ].x );
            bounds.Max.y = std::max( bounds.Max.y, corners[ i ].y );
        }
        projected_parts.push_back( projected );
        for ( int f = 0; f < 6; ++f )
        {
            face_t face{};
            face.colour = shades[ f ];
            for ( int vertex = 0; vertex < 4; ++vertex )
            {
                face.points[ vertex ] = corners[ indices[ f ][ vertex ] ];
                face.depth += face.points[ vertex ].z * 0.25f;
            }
            faces.push_back( face );
        }
    }

    const float scale = std::min( ( area.x - 64.0f ) / bounds.GetWidth( ), ( area.y - 72.0f ) / bounds.GetHeight( ) );
    const ImVec2 centre{ origin.x + area.x * 0.5f, origin.y + area.y * 0.5f };
    const ImVec2 model_centre = bounds.GetCenter( );
    const auto project = [&]( const vector3& p ) {
        return ImVec2( centre.x + ( p.x - model_centre.x ) * scale,
                       centre.y - ( p.y - model_centre.y ) * scale );
    };

    ImDrawList* draw = ImGui::GetWindowDrawList( );
    draw->PushClipRect( origin, ImVec2( origin.x + area.x, origin.y + area.y ), true );
    std::sort( faces.begin( ), faces.end( ), []( const face_t& a, const face_t& b ) { return a.depth > b.depth; } );
    for ( const auto& face : faces )
    {
        ImVec2 points[ 4 ];
        for ( int i = 0; i < 4; ++i )
            points[ i ] = project( face.points[ i ] );
        draw->AddConvexPolyFilled( points, 4, face.colour );
        draw->AddPolyline( points, 4, IM_COL32( 55, 61, 72, 255 ), ImDrawFlags_Closed, 1.0f );
    }

    for ( auto& part : projected_parts )
        for ( int i = 0; i < part.count; ++i )
            part.corners[ i ] = project( { part.corners[ i ].x, part.corners[ i ].y, 0 } );
    chams.render_projected( draw, std::move( projected_parts ) );
    const ImRect box{
        project( { bounds.Min.x, bounds.Max.y, 0 } ),
        project( { bounds.Max.x, bounds.Min.y, 0 } ) };
    const entity_t& sample = *local;
    if ( style.boxes )
        style.draw_box( draw, box, true );
    if ( style.names )
        style.draw_name( draw, box, sample );
    if ( style.distance )
        style.draw_distance( draw, box, 3.9f );
    if ( style.health_bar )
        style.draw_health_bar( draw, box, sample );
    if ( style.snap_lines )
        style.draw_snap_line( draw, box, ImVec2( centre.x, origin.y + area.y ) );

    draw->PopClipRect( );
    ImGui::End( );
}


