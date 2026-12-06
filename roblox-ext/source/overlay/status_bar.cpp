#include "status_bar.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

// The Windows headers define min and max as macros, which breaks every
// std::min and std::max below. imgui.h is included first by the header, so the
// macros are already in scope here.
#undef min
#undef max

#include <framework/build_tag.hpp>
#include <framework/globals.hpp>
#include <framework/roblox/visibility.hpp>

namespace
{
    // Rolling window for the frame rate.
    //
    // A single frame's reciprocal jumps by tens of frames per second whenever one
    // frame takes longer, so the raw value is unreadable. Averaging over half a
    // second keeps it responsive to a real change while removing the flicker.
    constexpr float fps_window_seconds = 0.5f;

    // Layout constants, in pixels. The bar is a fixed height so its background
    // and the text baselines line up regardless of which items are shown.
    constexpr float bar_height = 30.0f;
    constexpr float bar_padding_x = 12.0f;
    constexpr float bar_rounding = 8.0f;

    constexpr float separator_width = 1.0f;
    constexpr float item_gap = 10.0f;

    constexpr float icon_size = 14.0f;
    constexpr float icon_text_gap = 5.0f;

    float g_frame_accumulator = 0.0f;
    int g_frame_count = 0;

    // Fraction used by the signal icon, which encodes its value in how many of its
    // bars are lit. Passed through a file-scope variable rather than a parameter so
    // every icon shares one signature and they can be held in a single array.
    float g_signal_fraction = 1.0f;

    [[nodiscard]] ImU32 to_u32( const float rgba[ 4 ] )
    {
        return IM_COL32(
            static_cast< int >( std::clamp( rgba[ 0 ], 0.0f, 1.0f ) * 255.0f ),
            static_cast< int >( std::clamp( rgba[ 1 ], 0.0f, 1.0f ) * 255.0f ),
            static_cast< int >( std::clamp( rgba[ 2 ], 0.0f, 1.0f ) * 255.0f ),
            static_cast< int >( std::clamp( rgba[ 3 ], 0.0f, 1.0f ) * 255.0f ) );
    }

    [[nodiscard]] float text_width( const char* text )
    {
        return ImGui::CalcTextSize( text ).x;
    }

    // Formats seconds as hh:mm:ss, or mm:ss under an hour.
    void format_duration( double seconds, char* buffer, std::size_t capacity )
    {
        const auto total = static_cast< long long >( seconds );

        const long long hours = total / 3600;
        const long long minutes = ( total % 3600 ) / 60;
        const long long secs = total % 60;

        if ( hours > 0 )
            std::snprintf( buffer, capacity, "%02lld:%02lld:%02lld", hours, minutes, secs );
        else
            std::snprintf( buffer, capacity, "%02lld:%02lld", minutes, secs );
    }

    // --- icons ----------------------------------------------------------
    //
    // Drawn as primitives rather than loaded from an icon font. A font would add a
    // second atlas and a build step for five glyphs, and these scale without
    // blurring.

    // Cloud, for latency. Three lobes over a flat base.
    void draw_cloud( ImDrawList* draw, ImVec2 centre, float size, ImU32 colour )
    {
        const float radius = size * 0.26f;

        draw->AddCircleFilled( ImVec2( centre.x - radius * 1.15f, centre.y + radius * 0.35f ), radius * 0.80f, colour );
        draw->AddCircleFilled( ImVec2( centre.x, centre.y - radius * 0.35f ), radius * 1.05f, colour );
        draw->AddCircleFilled( ImVec2( centre.x + radius * 1.10f, centre.y + radius * 0.30f ), radius * 0.85f, colour );

        draw->AddRectFilled( ImVec2( centre.x - radius * 1.80f, centre.y + radius * 0.35f ),
                             ImVec2( centre.x + radius * 1.85f, centre.y + radius * 1.15f ),
                             colour,
                             radius * 0.4f );
    }

    // Stopwatch, for the session timer. Ring with a crown and a hand.
    void draw_stopwatch( ImDrawList* draw, ImVec2 centre, float size, ImU32 colour )
    {
        const float radius = size * 0.34f;

        draw->AddCircle( centre, radius, colour, 20, 1.4f );

        draw->AddRectFilled( ImVec2( centre.x - radius * 0.30f, centre.y - radius * 1.75f ),
                             ImVec2( centre.x + radius * 0.30f, centre.y - radius * 1.05f ),
                             colour,
                             1.0f );

        draw->AddLine( centre,
                       ImVec2( centre.x + radius * 0.52f, centre.y - radius * 0.52f ),
                       colour,
                       1.4f );
    }

    // Signal bars, for the frame rate. Four ascending bars, lit in proportion to
    // the rate held in g_signal_fraction.
    void draw_signal( ImDrawList* draw, ImVec2 centre, float size, ImU32 colour )
    {
        constexpr int bars = 4;
        const float bar_width = size * 0.15f;
        const float spacing = size * 0.21f;
        const float total = ( bars - 1 ) * spacing;
        const float start_x = centre.x - total * 0.5f - bar_width * 0.5f;
        const float base_y = centre.y + size * 0.42f;

        const int lit = std::clamp( static_cast< int >( std::ceil( g_signal_fraction * bars ) ), 1, bars );

        for ( int i = 0; i < bars; ++i )
        {
            const float height = size * ( 0.26f + 0.20f * static_cast< float >( i ) );

            // Unlit bars keep the hue but drop to a quarter alpha, so the icon
            // reads as a level rather than as four independent marks.
            const ImU32 bar_colour = i < lit ? colour : ( colour & 0x00FFFFFF ) | 0x40000000;

            draw->AddRectFilled( ImVec2( start_x + i * spacing, base_y - height ),
                                 ImVec2( start_x + i * spacing + bar_width, base_y ),
                                 bar_colour,
                                 1.0f );
        }
    }

    // Map pin, for the region. A circle over a tail, with the centre punched out.
    void draw_pin( ImDrawList* draw, ImVec2 centre, float size, ImU32 colour )
    {
        const float radius = size * 0.27f;
        const ImVec2 head{ centre.x, centre.y - radius * 0.55f };

        draw->AddCircleFilled( head, radius, colour, 16 );

        draw->AddTriangleFilled( ImVec2( head.x - radius * 0.70f, head.y + radius * 0.70f ),
                                 ImVec2( head.x + radius * 0.70f, head.y + radius * 0.70f ),
                                 ImVec2( head.x, centre.y + size * 0.45f ),
                                 colour );

        draw->AddCircleFilled( head, radius * 0.38f, IM_COL32( 18, 18, 22, 255 ), 12 );
    }

    // Cube, for the place version.
    void draw_cube( ImDrawList* draw, ImVec2 centre, float size, ImU32 colour )
    {
        const float half = size * 0.30f;
        const float depth = size * 0.20f;

        draw->AddRect( ImVec2( centre.x - half - depth * 0.5f, centre.y - half + depth * 0.5f ),
                       ImVec2( centre.x + half - depth * 0.5f, centre.y + half + depth * 0.5f ),
                       colour,
                       1.0f,
                       0,
                       1.2f );

        draw->AddLine( ImVec2( centre.x - half - depth * 0.5f, centre.y - half + depth * 0.5f ),
                       ImVec2( centre.x - half + depth * 0.5f, centre.y - half - depth * 0.5f ),
                       colour,
                       1.2f );

        draw->AddLine( ImVec2( centre.x - half + depth * 0.5f, centre.y - half - depth * 0.5f ),
                       ImVec2( centre.x + half + depth * 0.5f, centre.y - half - depth * 0.5f ),
                       colour,
                       1.2f );

        draw->AddLine( ImVec2( centre.x + half + depth * 0.5f, centre.y - half - depth * 0.5f ),
                       ImVec2( centre.x + half - depth * 0.5f, centre.y + half + depth * 0.5f ),
                       colour,
                       1.2f );
    }

    using icon_fn = void ( * )( ImDrawList*, ImVec2, float, ImU32 );

    // Text and widths for the current frame.
    //
    // Formatted once and used by both the measurement and the drawing, so the
    // reserved width and the drawn width cannot disagree. They did: the two paths
    // formatted the place version independently, and render() advanced the cursor
    // by a different amount than the background had been sized for, which pushed
    // the last item past the rounded edge.
    struct layout_t
    {
        char fps[ 32 ]{};
        char timer[ 32 ]{};
        char place[ 32 ]{};

        // Content width of each item, icon included. Zero when the item is off.
        float name_w = 0.0f;
        float fps_w = 0.0f;
        float ping_w = 0.0f;
        float timer_w = 0.0f;
        float region_w = 0.0f;
        float place_w = 0.0f;

        [[nodiscard]] float total( ) const
        {
            float width = bar_padding_x;
            bool first = true;

            const auto add = [ & ]( float content )
            {
                if ( content <= 0.0f )
                    return;

                // Every item after the first is preceded by a separator with a gap
                // on either side. This is the only place the separator cost is
                // written; both the measurement and the drawing advance by it.
                if ( !first )
                    width += item_gap + separator_width + item_gap;

                first = false;
                width += content;
            };

            add( name_w );
            add( fps_w );
            add( ping_w );
            add( timer_w );
            add( region_w );
            add( place_w );

            width += bar_padding_x;

            return width;
        }
    };

    [[nodiscard]] layout_t compute_layout( )
    {
        layout_t layout;

        if ( status_bar.show_name )
            layout.name_w = text_width( build_tag::product );

        if ( status_bar.show_fps )
        {
            std::snprintf( layout.fps, sizeof( layout.fps ), "%d fps", static_cast< int >( std::lround( status_bar.fps ) ) );
            layout.fps_w = icon_size + icon_text_gap + text_width( layout.fps );
        }

        if ( status_bar.show_ping )
        {
            // Reserved as though a real reading were present, so enabling ping
            // later does not resize the bar.
            layout.ping_w = icon_size + icon_text_gap + text_width( "8888 ms" );
        }

        if ( status_bar.show_timer )
        {
            format_duration( status_bar.session_seconds, layout.timer, sizeof( layout.timer ) );
            layout.timer_w = icon_size + icon_text_gap + text_width( layout.timer );
        }

        if ( status_bar.show_region )
            layout.region_w = icon_size + icon_text_gap + text_width( "88888, 88" );

        if ( status_bar.show_place )
        {
            if ( status_bar.place_version_valid )
                std::snprintf( layout.place, sizeof( layout.place ), "v%u", status_bar.place_version );
            else
                std::snprintf( layout.place, sizeof( layout.place ), "--" );

            layout.place_w = icon_size + icon_text_gap + text_width( layout.place );
        }

        return layout;
    }
}  // namespace

void status_bar_t::tick( float delta_seconds )
{
    // A frame longer than a second is not a frame rate, it is a stall: a
    // breakpoint, a resize, or the machine sleeping. Counting it would drag the
    // average down for half a second afterwards.
    if ( delta_seconds <= 0.0f || delta_seconds > 1.0f )
        return;

    g_frame_accumulator += delta_seconds;
    ++g_frame_count;

    session_seconds += delta_seconds;

    if ( g_frame_accumulator >= fps_window_seconds )
    {
        fps = static_cast< float >( g_frame_count ) / g_frame_accumulator;

        g_frame_accumulator = 0.0f;
        g_frame_count = 0;
    }
}

void status_bar_t::refresh_place_version( )
{
    place_version_valid = false;

    const auto state = game_state::read( );
    if ( !state.datamodel.valid( ) )
        return;

    std::uint32_t version = 0;
    if ( !g_memory.try_read( state.datamodel.address + Offsets::DataModel::PlaceVersion, version ) )
        return;

    // Zero is not a version. Reporting it as one would show "0" as though it had
    // been read from the server.
    if ( version == 0 || version > 100000000 )
        return;

    place_version = version;
    place_version_valid = true;
}

bool status_bar_t::any_item( ) const noexcept
{
    return show_name || show_fps || show_timer || show_place || show_ping || show_region;
}

float status_bar_t::measure_width( ) const
{
    if ( !enabled )
        return 0.0f;

    return compute_layout( ).total( );
}

void status_bar_t::render( ) const
{
    if ( !enabled || !any_item( ) )
        return;

    ImDrawList* draw = ImGui::GetBackgroundDrawList( );
    if ( !draw )
        return;

    const ImVec2 display = ImGui::GetIO( ).DisplaySize;

    if ( display.x < 1.0f || display.y < 1.0f )
        return;

    const layout_t layout = compute_layout( );
    const float width = layout.total( );

    // Horizontal placement.
    float x = margin;

    switch ( position )
    {
        case position_t::top_centre:
        case position_t::bottom_centre:
            x = ( display.x - width ) * 0.5f;
            break;

        case position_t::top_right:
        case position_t::bottom_right:
            x = display.x - width - margin;
            break;

        case position_t::top_left:
        case position_t::bottom_left:
        default:
            x = margin;
            break;
    }

    const bool at_bottom = position == position_t::bottom_left || position == position_t::bottom_centre ||
                           position == position_t::bottom_right;

    const float y = at_bottom ? display.y - bar_height - margin : margin;

    // Clamp inside the screen. A bar pushed off the edge by a small window would
    // otherwise be unreachable and unreadable, and the leftmost item is the one
    // worth keeping visible.
    x = std::clamp( x, 0.0f, std::max( 0.0f, display.x - width ) );
    const float clamped_y = std::clamp( y, 0.0f, std::max( 0.0f, display.y - bar_height ) );

    const ImVec2 min{ x, clamped_y };
    const ImVec2 max{ x + width, clamped_y + bar_height };

    const ImU32 background = IM_COL32( 16, 16, 20, static_cast< int >( std::clamp( background_opacity, 0.0f, 1.0f ) * 255.0f ) );
    const ImU32 border = IM_COL32( 255, 255, 255, 18 );

    draw->AddRectFilled( min, max, background, bar_rounding );
    draw->AddRect( min, max, border, bar_rounding, 0, 1.0f );

    const ImU32 accent_colour = to_u32( accent );
    const ImU32 text_colour = IM_COL32( 236, 236, 242, 255 );
    const ImU32 greyed_colour = IM_COL32( 96, 96, 106, 255 );

    // The items, in the order they appear. Each carries its own width so the walk
    // below advances by exactly what layout.total() reserved.
    struct entry_t
    {
        const char* text = nullptr;
        float width = 0.0f;
        ImU32 colour = 0;
        icon_fn icon = nullptr;
        float fraction = 1.0f;
    };

    entry_t entries[ 6 ];
    int count = 0;

    const auto push = [ & ]( const char* text, float item_width, ImU32 colour, icon_fn icon, float fraction )
    {
        if ( item_width <= 0.0f )
            return;

        entry_t& entry = entries[ count++ ];
        entry.text = text;
        entry.width = item_width;
        entry.colour = colour;
        entry.icon = icon;
        entry.fraction = fraction;
    };

    const char* name_text = build_tag::product;
    const char* ping_text = "-- ms";
    const char* region_text = "--";

    if ( show_name )
        push( name_text, layout.name_w, accent_colour, nullptr, 1.0f );

    if ( show_fps )
    {
        // Colour by rate, so a stall is visible without reading the number. The
        // thresholds are the ones a player notices, not arbitrary.
        const ImU32 colour = fps >= 55.0f  ? IM_COL32( 120, 220, 140, 255 )
                             : fps >= 30.0f ? IM_COL32( 230, 200, 110, 255 )
                                            : IM_COL32( 230, 110, 110, 255 );

        push( layout.fps, layout.fps_w, colour, &draw_signal, std::clamp( fps / 120.0f, 0.0f, 1.0f ) );
    }

    if ( show_ping )
    {
        // No source for latency on this client. Shown as a placeholder that is
        // visibly not a reading, greyed, rather than as a plausible number.
        push( ping_text, layout.ping_w, greyed_colour, &draw_cloud, 1.0f );
    }

    if ( show_timer )
        push( layout.timer, layout.timer_w, text_colour, &draw_stopwatch, 1.0f );

    if ( show_region )
        push( region_text, layout.region_w, greyed_colour, &draw_pin, 1.0f );

    if ( show_place )
        push( layout.place,
              layout.place_w,
              place_version_valid ? text_colour : greyed_colour,
              &draw_cube,
              1.0f );

    if ( count == 0 )
        return;

    const float text_height = ImGui::GetTextLineHeight( );
    const float centre_y = min.y + bar_height * 0.5f;

    float cursor = min.x + bar_padding_x;

    for ( int i = 0; i < count; ++i )
    {
        const entry_t& entry = entries[ i ];

        if ( i > 0 )
        {
            const float separator_x = cursor + item_gap;

            draw->AddLine( ImVec2( separator_x, min.y + 8.0f ),
                           ImVec2( separator_x, max.y - 8.0f ),
                           IM_COL32( 255, 255, 255, 26 ),
                           separator_width );

            cursor += item_gap + separator_width + item_gap;
        }

        if ( entry.icon )
        {
            // The signal icon reads its value from the shared fraction; every
            // other icon is a solid glyph and ignores it.
            if ( entry.icon == &draw_signal )
                g_signal_fraction = entry.fraction;

            entry.icon( draw, ImVec2( cursor + icon_size * 0.5f, centre_y ), icon_size, entry.colour );

            cursor += icon_size + icon_text_gap;
        }

        draw->AddText( ImVec2( cursor, centre_y - text_height * 0.5f ), entry.colour, entry.text );

        cursor += entry.width - ( entry.icon ? icon_size + icon_text_gap : 0.0f );
    }

    // Readiness dot: whether the geometry cache has published, which is what the
    // visibility colouring depends on.
    const ImU32 ready_colour = geometry_ready ? IM_COL32( 120, 220, 140, 200 ) : IM_COL32( 230, 200, 110, 200 );

    draw->AddCircleFilled( ImVec2( max.x - 7.0f, min.y + 7.0f ), 2.4f, ready_colour, 8 );
}
