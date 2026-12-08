// Must precede every include. features/visuals.hpp pulls in imgui_internal.h,
// and once imgui.h has been parsed without this macro the ImVec2 operators are
// permanently absent from the translation unit.
#ifndef IMGUI_DEFINE_MATH_OPERATORS
#define IMGUI_DEFINE_MATH_OPERATORS
#endif

#include "menu.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <cstdio>
#include <string>
#include <vector>

#include <features/aimbot.hpp>
#include <features/chams.hpp>
#include <features/visuals.hpp>
#include <framework/build_tag.hpp>
#include <framework/entities/entities.hpp>
#include <framework/globals.hpp>
#include <framework/memory/native_api.hpp>
#include <framework/roblox/visibility.hpp>
#include <overlay/overlay.hpp>
#include <overlay/preview.hpp>
#include <overlay/status_bar.hpp>
#include <overlay/ui_style.hpp>
#include <overlay/ui_widgets.hpp>

namespace
{
    constexpr const char* build_date = __DATE__;

    constexpr float menu_width = 920.0f;
    int g_current_tab = 0;

    // --- aimbot tab -------------------------------------------------------

    void render_aiming_column( float width )
    {
        if ( ui::begin_child( "Aimbot", ImVec2( width, 0 ) ) )
        {
            ui::checkbox( "Enabled", &aimbot.enabled );
            int key_index = 1;
            static const int key_values[] = { 2, 1, 4, 5, 6, 0x10, 0x11 };
            static const std::vector<const char*> keys = { "Right mouse", "Left mouse", "Middle mouse", "Mouse 4", "Mouse 5", "Shift", "Ctrl" };
            for ( int i = 0; i < int( keys.size() ); ++i )
                if ( key_values[i] == aimbot.activation_key ) key_index = i;
            if ( ui::combo( "Activation", &key_index, keys ) ) aimbot.activation_key = key_values[key_index];
            if ( aimbot.activation_key == VK_RBUTTON )
                ImGui::TextDisabled( "Right mouse pauses aim in third person." );
            ui::checkbox( "Sticky aim", &aimbot.sticky_aim );
            static const std::vector<const char*> modes = { "Closest to mouse", "Closest to player", "Lowest health" };
            int mode = static_cast<int>(aimbot.mode);
            if ( ui::combo( "Priority", &mode, modes ) ) aimbot.mode = static_cast<aim_mode_t>(mode);
            static const std::vector<const char*> bones = { "Head", "HumanoidRootPart", "Nearest bone" };
            int bone = static_cast<int>(aimbot.bone);
            if ( ui::combo( "Hitbox", &bone, bones ) ) aimbot.bone = static_cast<aim_bone_t>(bone);
            ui::end_child();
        }
        if ( ui::begin_child( "Field of view", ImVec2( width, 0 ) ) )
        {
            ui::slider_float( "Radius", &aimbot.fov, 10, 800, "%.0f px" );
            ui::checkbox( "Draw circle", &aimbot.draw_fov_circle );
            ui::checkbox( "Target marker", &aimbot.draw_target_marker );
            ui::end_child();
        }
    }

    void render_aiming_status_column( float width )
    {
        if ( ui::begin_child( "Smoothing", ImVec2( width, 0 ) ) )
        {
            ui::slider_float( "Smoothness", &aimbot.smoothness, aimbot_t::minimum_smoothness, 30, "%.1f" );
            ui::slider_float( "Bone offset", &aimbot.bone_offset, .1f, 1, "%.2f" );
            ui::slider_float( "Max distance", &aimbot.max_distance_studs, 10, 5000, "%.0f studs" );
            ui::end_child();
        }
        if ( ui::begin_child( "Target filters", ImVec2( width, 0 ) ) )
        {
            ui::checkbox( "Visible only", &aimbot.visible_only );
            ui::checkbox( "Ignore teammates", &aimbot.team_check );
            ui::checkbox( "Ignore dead", &aimbot.ignore_dead );
            ui::end_child();
        }
        if ( ui::begin_child( "Session", ImVec2( width, 0 ) ) )
        {
            ImGui::TextDisabled( "Target" ); ImGui::SameLine();
            ImGui::TextUnformatted( aimbot.last_had_target ? aimbot.last_target.c_str() : "None" );
            ImGui::TextDisabled( "%zu players in cache", cache::get_snapshot().size() );
            if ( aimbot.cursor_blocked_by_camera )
                ImGui::TextDisabled( "Paused: third-person camera drag" );
            if ( aimbot.last_first_person )
                ImGui::TextDisabled( "Input: first-person relative mouse" );
            ui::end_child();
        }
    }

    // --- visual tab -------------------------------------------------------

    void render_esp_column( float group_width )
    {
        if ( ui::begin_child( "ESP", ImVec2( group_width, 0.0f ) ) )
        {
            ui::checkbox( "Self", &visuals.self );

            ui::checkbox( "Draw box", &visuals.boxes );

            static std::vector< const char* > box_styles = { "Full", "Corner" };
            int box_style = static_cast< int >( visuals.box_style );
            if ( ui::combo( "Box style", &box_style, box_styles ) )
                visuals.box_style = static_cast< box_style_t >( box_style );

            ui::checkbox( "Draw healthbar", &visuals.health_bar );

            ui::checkbox( "Draw name", &visuals.names );

            ui::checkbox( "Draw distance", &visuals.distance );

            ui::checkbox( "Draw snap lines", &visuals.snap_lines );

            ui::end_child();
        }
        if ( ui::begin_child( "Filters & visibility", ImVec2( group_width, 0 ) ) )
        {

            ui::checkbox( "Ignore dead", &visuals.ignore_dead );
            ui::checkbox( "Team check", &visuals.team_check );

            if ( visuals.team_check )
            {
                ImGui::TextColored( ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ), "teams detected: %zu", menu::team_count( ) );

                if ( menu::team_count( ) <= 1 )
                    ImGui::TextDisabled( "one side: every player counts as friendly, nothing will be drawn" );
                else
                    ImGui::TextDisabled( "hides players on your team" );
            }

            ui::separator_text( "Visibility" );

            ui::checkbox( "Visible check", &visuals.visible_check );

            if ( visuals.visible_check )
            {
                ImGui::Text( "visible" );
                ImGui::SameLine( ImGui::GetWindowContentRegionMax( ).x - ImGui::GetFrameHeight( ) );
                ImGui::ColorEdit4( "##vis_col", visuals.visible_colour, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaPreviewHalf );

                ImGui::Text( "occluded" );
                ImGui::SameLine( ImGui::GetWindowContentRegionMax( ).x - ImGui::GetFrameHeight( ) );
                ImGui::ColorEdit4( "##occ_col", visuals.occluded_colour, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaPreviewHalf );

                ui::checkbox( "Hide occluded", &visuals.visible_only );

                ImGui::Text( "geometry: %zu boxes", visibility::box_count( ) );

                if ( visibility::box_count( ) == 0 )
                    ImGui::TextDisabled( "%s", visibility::last_stage( ) );
                else
                    ImGui::TextDisabled( "line of sight is tested against cached world geometry" );
            }


            ui::end_child();
        }
    }

    void render_chams_column( float group_width )
    {
        if ( ui::begin_child( "Chams", ImVec2( group_width, 0 ) ) )
        {


            ui::checkbox( "Enable chams", &chams.enabled );

            if ( chams.enabled )
            {
                ui::colour_toggle( "Fill", &chams.fill, "##chams_fill", chams.fill_colour );

                ui::colour_toggle( "Outline", &chams.outline, "##chams_outline", chams.outline_colour );

                if ( chams.outline )
                    ui::slider_float( "Outline width", &chams.outline_thickness, 0.5f, 4.0f, "%.1f px" );

                ui::slider_float( "Body expand", &chams.expand, 1.0f, 1.4f, "%.2f" );

                ui::checkbox( "Sort by depth", &chams.sort_by_depth );
                ui::checkbox( "Skip head", &chams.skip_head );


            }

            ui::end_child( );
        }
    }

    void render_visual_settings_column( float group_width )
    {
        if ( ui::begin_child( "Settings", ImVec2( group_width, 0.0f ) ) )
        {
            ui::slider_float( "Max distance", &visuals.max_distance, 10.0f, 2000.0f, "%.0f m" );

            static std::vector< const char* > snap_origins = { "Mouse", "Bottom", "Top" };
            int origin = static_cast< int >( visuals.snap_origin );
            if ( ui::combo( "Snap origin", &origin, snap_origins ) )
                visuals.snap_origin = static_cast< snap_origin_t >( origin );

            ui::checkbox( "Character preview", &preview.enabled );

            ui::end_child( );
        }
    }

    // --- settings tab -----------------------------------------------------

    void render_theme_column( float group_width )
    {
        if ( ui::begin_child( "Theme", ImVec2( group_width, 0.0f ) ) )
        {
            ImGuiStyle& style = ImGui::GetStyle( );

            ImGui::Text( "Accent" );
            ImGui::SameLine( ImGui::GetWindowContentRegionMax( ).x - ImGui::GetFrameHeight( ) );
            ImGui::ColorEdit4( "##accent", ui::accent_rgba, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaPreviewHalf );

            ImGui::Text( "Accent active" );
            ImGui::SameLine( ImGui::GetWindowContentRegionMax( ).x - ImGui::GetFrameHeight( ) );
            ImGui::ColorEdit4( "##accent_active", ui::accent_active_rgba, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaPreviewHalf );

            ui::separator_text( "Palette" );

            ImGui::Text( "Window background" );
            ImGui::SameLine( ImGui::GetWindowContentRegionMax( ).x - ImGui::GetFrameHeight( ) );
            ImGui::ColorEdit4( "##window_bg", &style.Colors[ ImGuiCol_WindowBg ].x, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaPreviewHalf );

            ImGui::Text( "Child background" );
            ImGui::SameLine( ImGui::GetWindowContentRegionMax( ).x - ImGui::GetFrameHeight( ) );
            ImGui::ColorEdit4( "##child_bg", &style.Colors[ ImGuiCol_ChildBg ].x, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaPreviewHalf );

            ImGui::Text( "Border" );
            ImGui::SameLine( ImGui::GetWindowContentRegionMax( ).x - ImGui::GetFrameHeight( ) );
            ImGui::ColorEdit4( "##border", &style.Colors[ ImGuiCol_Border ].x, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaPreviewHalf );

            ImGui::Text( "Text" );
            ImGui::SameLine( ImGui::GetWindowContentRegionMax( ).x - ImGui::GetFrameHeight( ) );
            ImGui::ColorEdit4( "##text", &style.Colors[ ImGuiCol_Text ].x, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaPreviewHalf );

            ui::separator_text( "Reset" );

            if ( ui::button( "Restore default style", ImVec2( ImGui::GetContentRegionAvail( ).x, 0.0f ) ) )
            {
                ui::apply_style( );
                ui::accent_rgba[ 0 ] = 0.0f;
                ui::accent_rgba[ 1 ] = 0.658f;
                ui::accent_rgba[ 2 ] = 0.729f;
                ui::accent_rgba[ 3 ] = 1.0f;
                ui::accent_active_rgba[ 0 ] = 0.0f;
                ui::accent_active_rgba[ 1 ] = 0.521f;
                ui::accent_active_rgba[ 2 ] = 0.580f;
                ui::accent_active_rgba[ 3 ] = 1.0f;
            }

            ui::end_child( );
        }
    }

    void render_options_column( float group_width, bool& vsync )
    {
        if ( ui::begin_child( "Options", ImVec2( group_width, 0.0f ) ) )
        {
            ui::checkbox( "VSync", &vsync );
            ui::checkbox( "Background blur", &g_overlay.background_blur );
            if ( g_overlay.background_blur )
                ImGui::TextWrapped( "Disable if the background becomes opaque on this PC." );
            ui::checkbox( "Streamproof (OBS / Discord)", &g_overlay.streamproof );
            if ( g_overlay.streamproof )
            {
                if ( g_overlay.streamproof_applied )
                    ImGui::TextDisabled( "Windows capture exclusion active" );
                else
                    ImGui::TextWrapped( "Capture exclusion unavailable (Windows error %lu)", g_overlay.streamproof_error );
                ImGui::TextWrapped( "Compatibility depends on the capture method. Check your recording or stream preview." );
            }
            ui::checkbox( "Hide when game unfocused", &g_overlay.hide_when_unfocused );

            ImGui::TextWrapped(
                "Hides the overlay and stops the aimbot while another window has focus. The menu always stays "
                "visible, so this can be turned back off." );

            ui::separator_text( "Status bar" );

            ui::checkbox( "Show status bar", &status_bar.enabled );

            if ( status_bar.enabled )
            {
                const std::vector< const char* > positions = {
                    "Top left", "Top centre", "Top right", "Bottom left", "Bottom centre", "Bottom right",
                };

                int position = static_cast< int >( status_bar.position );
                if ( ui::combo( "Position", &position, positions ) )
                    status_bar.position = static_cast< status_bar_t::position_t >( position );

                ui::slider_float( "Margin", &status_bar.margin, 0.0f, 200.0f, "%.0f px" );
                ui::slider_float( "Opacity", &status_bar.background_opacity, 0.2f, 1.0f, "%.2f" );

                ImGui::Text( "Items" );
                ImGui::SameLine( ImGui::GetWindowContentRegionMax( ).x - ImGui::GetFrameHeight( ) );
                ImGui::ColorEdit4( "##bar_accent", status_bar.accent, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaPreviewHalf );

                ui::checkbox( "Name", &status_bar.show_name );
                ui::checkbox( "Fps", &status_bar.show_fps );
                ui::checkbox( "Session timer", &status_bar.show_timer );
                ui::checkbox( "Place version", &status_bar.show_place );

                // These two are kept in the list so the layout is final, but they
                // have no source on this client and are disabled rather than
                // offering a control that would do nothing.
                ImGui::BeginDisabled( );
                bool unavailable = false;
                ui::checkbox( "Ping (unavailable)", &unavailable );
                ui::checkbox( "Region (unavailable)", &unavailable );
                ImGui::EndDisabled( );

                ImGui::TextDisabled( "no latency or region field exists in the client" );
            }

            ui::separator_text( "Keybinds" );

            ImGui::TextDisabled( "INSERT" );
            ImGui::SameLine( ImGui::GetContentRegionAvail( ).x + ImGui::GetStyle( ).WindowPadding.x - 70.0f );
            ImGui::Text( "toggle menu" );

            ImGui::TextDisabled( "END" );
            ImGui::SameLine( ImGui::GetContentRegionAvail( ).x + ImGui::GetStyle( ).WindowPadding.x - 70.0f );
            ImGui::Text( "exit" );

            ui::separator_text( "About" );

            // The build tag, visible in the panel as well as in the report. A
            // screenshot of the menu identifies the copy.
            ImGui::TextWrapped( "%s", build_tag::line( ) );



            ui::end_child( );
        }
    }

    // --- diagnostics tab --------------------------------------------------

    void render_diagnostics_column( float group_width )
    {
        if ( ui::begin_child( "Runtime", ImVec2( group_width, 0.0f ) ) )
        {
            const auto state = game_state::read( );

            ImGui::Text( "target" );
            ImGui::SameLine( ImGui::GetContentRegionAvail( ).x + ImGui::GetStyle( ).WindowPadding.x - 160.0f );
            ImGui::TextColored( state.has_datamodel ? ImGui::GetStyleColorVec4( ImGuiCol_SliderGrab )
                                                    : ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ),
                                "%s",
                                state.has_datamodel ? "attached" : "waiting" );

            ImGui::Text( "local player" );
            ImGui::SameLine( ImGui::GetContentRegionAvail( ).x + ImGui::GetStyle( ).WindowPadding.x - 160.0f );
            ImGui::TextColored( state.has_local_player ? ImGui::GetStyleColorVec4( ImGuiCol_SliderGrab )
                                                       : ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ),
                                "%s",
                                state.has_local_player ? "resolved" : "not resolved" );

            ImGui::Text( "entities" );
            ImGui::SameLine( ImGui::GetContentRegionAvail( ).x + ImGui::GetStyle( ).WindowPadding.x - 160.0f );
            ImGui::Text( "%zu", cache::get_snapshot( ).size( ) );

            ImGui::Text( "viewport" );
            ImGui::SameLine( ImGui::GetContentRegionAvail( ).x + ImGui::GetStyle( ).WindowPadding.x - 160.0f );
            ImGui::Text( "%.0f x %.0f", visuals.frame.dimensions.x, visuals.frame.dimensions.y );

            ui::separator_text( "Syscalls" );

            ImGui::Text( "%s", native_api::status_string( ) );
            ImGui::TextDisabled( "R resolved from stub, H from export, . failed" );

            ImGui::Text( "read 0x%X  write 0x%X  alloc 0x%X",
                         native_api::info( native_api::call_id::read_virtual_memory ).ssn,
                         native_api::info( native_api::call_id::write_virtual_memory ).ssn,
                         native_api::info( native_api::call_id::alloc_virtual_memory ).ssn );

            ui::end_child( );
        }
    }

    void render_memory_column( float group_width )
    {
        if ( ui::begin_child( "Memory", ImVec2( group_width, 0.0f ) ) )
        {
            ImGui::Text( "failed" );
            ImGui::SameLine( ImGui::GetContentRegionAvail( ).x + ImGui::GetStyle( ).WindowPadding.x - 160.0f );
            ImGui::Text( "%llu", static_cast< unsigned long long >( g_memory.failed_reads( ) ) );

            ImGui::Text( "  buffered" );
            ImGui::SameLine( ImGui::GetContentRegionAvail( ).x + ImGui::GetStyle( ).WindowPadding.x - 160.0f );
            ImGui::Text( "%llu", static_cast< unsigned long long >( g_memory.failed_buffered_reads( ) ) );

            ImGui::Text( "  typed" );
            ImGui::SameLine( ImGui::GetContentRegionAvail( ).x + ImGui::GetStyle( ).WindowPadding.x - 160.0f );
            ImGui::Text( "%llu", static_cast< unsigned long long >( g_memory.failed_typed_reads( ) ) );

            ImGui::Text( "partial" );
            ImGui::SameLine( ImGui::GetContentRegionAvail( ).x + ImGui::GetStyle( ).WindowPadding.x - 160.0f );
            ImGui::Text( "%llu", static_cast< unsigned long long >( g_memory.partial_read_count( ) ) );

            ui::separator_text( "Version" );

            {
                std::shared_lock lock( g_game_mutex );
                ImGui::TextWrapped( "%s", game.status_line.empty( ) ? "not checked" : game.status_line.c_str( ) );
            }

            ui::separator_text( "Image" );

            ImGui::Text( "pid" );
            ImGui::SameLine( ImGui::GetContentRegionAvail( ).x + ImGui::GetStyle( ).WindowPadding.x - 160.0f );
            ImGui::Text( "%d", g_memory.pid );

            ImGui::Text( "base" );
            ImGui::SameLine( ImGui::GetContentRegionAvail( ).x + ImGui::GetStyle( ).WindowPadding.x - 160.0f );
            ImGui::Text( "0x%llX", static_cast< unsigned long long >( g_memory.base ) );

            ui::end_child( );
        }
    }

    // Builds the text that goes to the clipboard and to --probe.
    //
    // Deliberately a superset of what the Diagnostics tab shows. The point is to
    // explain a broken state to someone who cannot see the menu, so it includes
    // the fields that are awkward to read off a screenshot: the resolved syscall
    // numbers, the trampoline region, the parsed client version and the
    // environment. Every value comes from the same accessors the interface uses.
    [[nodiscard]] std::string collect_report( )
    {
        const auto state = game_state::read( );
        const auto snapshot = cache::get_snapshot( );

        std::string report;
        report.reserve( 2048 );

        char line[ 512 ];

        // Lambda with a variadic template so the format string is checked at the
        // call site rather than through a printf wrapper that would warn.
        auto add = [ & ]( const char* format, auto... args )
        {
            std::snprintf( line, sizeof( line ), format, args... );
            report += line;
            report += '\n';
        };

        add( "%s diagnostics", build_tag::product );
        add( "build             : %s", build_tag::line( ) );
        add( "build date        : %s", build_date );
        add( "" );

        add( "--- target ---" );
        add( "pid               : %d", g_memory.pid );
        add( "handle valid      : %s", g_memory.valid( ) ? "yes" : "no" );
        add( "image base        : 0x%llX", static_cast< unsigned long long >( g_memory.base ) );
        add( "attach            : %s", state.has_datamodel ? "attached" : "waiting" );
        add( "local player      : %s", state.has_local_player ? "resolved" : "not resolved" );
        add( "" );

        add( "--- version ---" );
        add( "offset release tag : %s", Offsets::ClientVersion.c_str( ) );
        add( "client running    : %s", state.version.running.empty( ) ? "(unread)" : state.version.running.c_str( ) );
        add( "version check     : disabled" );
        add( "" );

        add( "--- syscalls ---" );
        add( "status            : %s", native_api::status_string( ) );
        add( "legend            : R=resolved from stub, H=from export, .=failed" );
        add( "trampoline region : 0x%llX  %zu bytes",
             static_cast< unsigned long long >( native_api::trampoline_base( ) ),
             native_api::trampoline_size( ) );

        for ( int i = 0; i < static_cast< int >( native_api::call_id::count ); ++i )
        {
            const auto& call = native_api::info( static_cast< native_api::call_id >( i ) );

            add( "  %-26s ssn=0x%04X  ntdll=0x%llX  tramp=0x%llX  %s",
                 call.ntdll_export,
                 call.ssn,
                 static_cast< unsigned long long >( call.ntdll_stub ),
                 static_cast< unsigned long long >( call.trampoline ),
                 call.direct ? "direct" : "far" );
        }

        add( "" );

        add( "--- memory ---" );
        add( "failed total      : %llu", static_cast< unsigned long long >( g_memory.failed_reads( ) ) );
        add( "  buffered        : %llu", static_cast< unsigned long long >( g_memory.failed_buffered_reads( ) ) );
        add( "  typed           : %llu", static_cast< unsigned long long >( g_memory.failed_typed_reads( ) ) );
        add( "partial reads     : %llu", static_cast< unsigned long long >( g_memory.partial_read_count( ) ) );
        add( "heap str failures : %zu", g_heap_string_failure_count );
        add( "" );

        add( "--- scene ---" );
        add( "entities          : %zu", snapshot.size( ) );
        add( "viewport          : %.0f x %.0f", visuals.frame.dimensions.x, visuals.frame.dimensions.y );
        add( "camera            : %s", visuals.frame.has_camera ? "resolved" : "not resolved" );

        // Sound tracking is implemented in framework/entities/sound_tracking.cpp and
        // disabled in entities.cpp. Its diagnostics are not shown because a section
        // that always reads zero invites the reader to trust a mechanism that is not
        // running.
        //
        // The counts that matter, and that a re-enable must report: how many ids the
        // catalogue found, how many of those look like real assets, how many voices
        // are playing, and how many sounds were matched to a player. Without them a
        // matcher receiving nothing looks exactly like one that is working and
        // disagreeing with the scene.

        // Bone keys per entity. This is what the aimbot matches against by name,
        // so a missing or mangled key explains a bone mode that never selects
        // anything, without needing a separate memory dump to find out.
        if ( !snapshot.empty( ) )
        {
            add( "" );
            add( "--- bones ---" );

            for ( const auto& entity : snapshot )
            {
                add( "entity '%s'%s  humanoid=%s  %zu bones",
                     entity.name.empty( ) ? "(unnamed)" : entity.name.c_str( ),
                     entity.self ? " (self)" : "",
                     entity.humanoid ? "yes" : "no",
                     entity.bones.size( ) );

                std::string keys;
                for ( const auto& bone : entity.bones )
                {
                    if ( !keys.empty( ) )
                        keys += ", ";

                    keys += bone.key.empty( ) ? "(empty)" : bone.key;
                }

                add( "  %s", keys.c_str( ) );
            }
        }

        add( "" );

        add( "--- aimbot ---" );
        add( "enabled           : %s", aimbot.enabled ? "yes" : "no" );
        add( "key held          : %s", aimbot.held( ) ? "yes" : "no" );
        add( "activation key    : %d", aimbot.activation_key );
        add( "mode              : %d", static_cast< int >( aimbot.mode ) );
        add( "bone              : %d", static_cast< int >( aimbot.bone ) );
        add( "fov               : %.0f px", aimbot.fov );
        add( "smoothness        : %.1f", aimbot.smoothness );
        add( "sticky aim        : %s", aimbot.sticky_aim ? "yes" : "no" );

        // The visibility filter and what it is testing against. Without these two
        // lines the difference between "the filter rejects everything" and "the
        // filter is not running" is invisible from outside.
        add( "visible only      : %s", aimbot.visible_only ? "yes" : "no" );
        add( "ignore dead       : %s", aimbot.ignore_dead ? "yes" : "no" );
        add( "team check        : %s", aimbot.team_check ? "yes" : "no" );
        add( "teams detected    : %zu", menu::team_count( ) );
        add( "geometry boxes    : %zu", visibility::box_count( ) );
        add( "geometry stage    : %s", visibility::last_stage( ) );
        add( "camera resolved   : %s", visuals.frame.has_camera ? "yes" : "no" );
        add( "camera position   : %.1f, %.1f, %.1f",
             visuals.frame.camera_position.x,
             visuals.frame.camera_position.y,
             visuals.frame.camera_position.z );

        // Whether the filter ran at all, and what it decided. A filter that never
        // runs and one that rejects everything both produce "no target", and the
        // two need different fixes.
        add( "filter reached    : %s", aimbot.last_visibility_ran ? "yes" : "no" );
        add( "candidates tested : %d", aimbot.last_candidates_seen );
        add( "candidates passed : %d", aimbot.last_candidates_visible );
        add( "current target    : %s",
             aimbot.last_had_target ? ( aimbot.last_target.empty( ) ? "(unnamed)" : aimbot.last_target.c_str( ) ) : "none" );
        add( "target distance   : %.0f px", aimbot.last_fov_distance );
        add( "" );

        add( "--- visuals ---" );
        add( "boxes             : %s", visuals.boxes ? "yes" : "no" );
        add( "health bar        : %s", visuals.health_bar ? "yes" : "no" );
        add( "names             : %s", visuals.names ? "yes" : "no" );
        add( "distance          : %s", visuals.distance ? "yes" : "no" );
        add( "snap lines        : %s", visuals.snap_lines ? "yes" : "no" );
        add( "max distance      : %.0f m", visuals.max_distance );
        add( "" );

        add( "--- environment ---" );
        add( "virtual desktop   : %d x %d at (%d,%d)",
             GetSystemMetrics( SM_CXVIRTUALSCREEN ),
             GetSystemMetrics( SM_CYVIRTUALSCREEN ),
             GetSystemMetrics( SM_XVIRTUALSCREEN ),
             GetSystemMetrics( SM_YVIRTUALSCREEN ) );

        add( "" );

        add( "--- overlay ---" );
        add( "vsync             : %s", g_overlay.vsync ? "yes" : "no" );
        add( "background blur   : %s", g_overlay.background_blur ? "yes" : "no" );
        add( "hide when unfocused: %s", g_overlay.hide_when_unfocused ? "yes" : "no" );
        add( "overlay hidden    : %s", g_overlay.overlay_hidden ? "yes" : "no" );
        add( "game focused      : %s", aimbot_t::game_is_foreground( ) ? "yes" : "no" );
        add( "game window       : 0x%llX", static_cast< unsigned long long >( reinterpret_cast< std::uintptr_t >( aimbot_t::find_game_window( ) ) ) );
        add( "streamproof       : requested=%s applied=%s error=%lu", g_overlay.streamproof ? "yes" : "no",
             g_overlay.streamproof_applied ? "yes" : "no", g_overlay.streamproof_error );

        // Reads the affinity back from the window so the report reflects what the
        // compositor sees rather than a cached flag.
        if ( g_overlay.hwnd )
        {
            DWORD affinity = 0;
            if ( GetWindowDisplayAffinity( g_overlay.hwnd, &affinity ) )
                add( "window affinity  : 0x%lX", affinity );
            else
                add( "window affinity  : query failed (%lu)", GetLastError( ) );
        }

        return report;
    }

    void render_diagnostics_tab( float group_width )
    {
        render_diagnostics_column( group_width );
        ImGui::SameLine( );
        render_memory_column( group_width );

        // Copy button spans both columns, below them.
        ImGui::Dummy( ImVec2( 0.0f, ImGui::GetStyle( ).ItemSpacing.y ) );

        const float full_width = ImGui::GetContentRegionAvail( ).x;

        static std::string copied_feedback;
        static unsigned long long copied_at = 0;

        if ( ui::button( "Copy diagnostics to clipboard", ImVec2( full_width, 0.0f ) ) )
        {
            const std::string report = collect_report( );
            ImGui::SetClipboardText( report.c_str( ) );

            copied_feedback = "copied " + std::to_string( report.size( ) ) + " bytes";
            copied_at = GetTickCount64( );
        }

        // Confirmation fades after a few seconds so the panel does not keep a
        // stale message from an earlier click.
        if ( !copied_feedback.empty( ) && GetTickCount64( ) - copied_at < 3000 )
        {
            ImGui::TextColored( ImGui::GetStyleColorVec4( ImGuiCol_SliderGrab ), "%s", copied_feedback.c_str( ) );
        }
        else if ( !copied_feedback.empty( ) )
        {
            copied_feedback.clear( );
        }
    }
}  // namespace

namespace menu
{
    std::size_t team_count( )
    {
        const std::vector< entity_t > snapshot = cache::get_snapshot( );

        // A sorted set of the resolved ids. The count is over the entities the
        // cache holds, which is what the filters act on, rather than over the
        // server's Team instances -- the two can differ when a team has no players.
        std::vector< std::uint64_t > ids;
        ids.reserve( snapshot.size( ) );

        for ( const auto& entity : snapshot )
        {
            if ( entity.team_resolved )
                ids.push_back( entity.team_id );
        }

        std::sort( ids.begin( ), ids.end( ) );
        ids.erase( std::unique( ids.begin( ), ids.end( ) ), ids.end( ) );

        return ids.size( );
    }

    std::string build_diagnostics_report( )
    {
        return collect_report( );
    }

    void reset( )
    {
        ui::forget_colour_states( );
    }

    void render( )
    {
        const ImVec2 display = ImGui::GetIO( ).DisplaySize;
        const float width = std::min( menu_width, std::max( 640.0f, display.x - 40.0f ) );
        const float height = std::min( 680.0f, std::max( 480.0f, display.y - 40.0f ) );
        ImGui::SetNextWindowSize( ImVec2( width, height ), ImGuiCond_Always );
        ImGui::SetNextWindowPos( display * .5f, ImGuiCond_Always, ImVec2( .5f, .5f ) );
        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2( 0, 0 ) );
        ImGui::PushStyleVar( ImGuiStyleVar_WindowBorderSize, 0 );
        const bool open = ImGui::Begin( "##menu", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollWithMouse );
        ImGui::PopStyleVar( 2 );
        if ( !open ) { ImGui::End(); return; }

        const ImVec2 pos = ImGui::GetWindowPos( );
        auto* draw = ImGui::GetWindowDrawList( );
        draw->AddRectFilled( pos, pos + ImVec2( width, height ), IM_COL32( 9, 10, 13, 249 ), 14.0f );
        draw->AddRect( pos, pos + ImVec2( width, height ), IM_COL32( 255, 255, 255, 22 ), 14.0f, 0, 1.0f );

        const float sidebar_width = 164.0f;
        draw->AddLine( pos + ImVec2( 18, 57 ), pos + ImVec2( width - 18, 57 ), IM_COL32( 255, 255, 255, 18 ) );
        draw->AddLine( pos + ImVec2( sidebar_width, 58 ), pos + ImVec2( sidebar_width, height - 18 ), IM_COL32( 255, 255, 255, 17 ) );

        ImGui::SetCursorPos( ImVec2( 20, 17 ) );
        ImGui::TextColored( ImVec4( 0.91f, 0.93f, 0.97f, 1.0f ), "rave" );
        ImGui::SameLine( 0, 9 );
        ImGui::SetCursorPosY( 19 );
        ImGui::TextDisabled( "TEST BUILD" );

        ImGui::SetCursorPos( ImVec2( 15, 75 ) );
        ui::nav_section( "AIMBOT" );
        ui::nav_item( "Aimbot", &g_current_tab, 0, ImVec2( sidebar_width - 28, 36 ) );
        ui::nav_section( "COMMON" );
        ui::nav_item( "Visuals", &g_current_tab, 1, ImVec2( sidebar_width - 28, 36 ) );
        ui::nav_section( "SYSTEM" );
        ui::nav_item( "Options", &g_current_tab, 2, ImVec2( sidebar_width - 28, 36 ) );
        ui::nav_item( "Diagnostics", &g_current_tab, 3, ImVec2( sidebar_width - 28, 36 ) );

        ImGui::SetCursorPos( ImVec2( 16, height - 66 ) );
        draw->AddCircleFilled( pos + ImVec2( 29, height - 48 ), 12, IM_COL32( 34, 37, 44, 255 ) );
        draw->AddCircleFilled( pos + ImVec2( 29, height - 48 ), 4, ui::hex_u32( ui::colour::accent ) );
        ImGui::SetCursorPos( ImVec2( 49, height - 61 ) );
        ImGui::TextUnformatted( "rave" );
        ImGui::SetCursorPos( ImVec2( 49, height - 42 ) );
        ImGui::TextDisabled( "local overlay" );

        static const char* titles[] = { "Aimbot", "Visuals", "Options", "Diagnostics" };
        static const char* subtitles[] = {
            "Target selection and input settings",
            "Player overlay and appearance settings",
            "Interface and runtime preferences",
            "Process, memory and attachment status"
        };
        const float content_x = sidebar_width + 22.0f;
        const float content_width = width - content_x - 20.0f;
        ImGui::SetCursorPos( ImVec2( content_x, 72 ) );
        ImGui::TextColored( ImVec4( 0.92f, 0.93f, 0.96f, 1.0f ), "%s", titles[ g_current_tab ] );
        ImGui::SetCursorPos( ImVec2( content_x, 95 ) );
        ImGui::TextDisabled( "%s", subtitles[ g_current_tab ] );

        ImGui::SetCursorPos( ImVec2( content_x, 122 ) );
        const ImVec2 content_size( content_width, height - 170.0f );
        if ( ImGui::BeginChild( "##content", content_size, ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground ) )
        {
            const float group_width = std::max( 160.0f, ( ImGui::GetContentRegionAvail( ).x - 18.0f ) * 0.5f );
            if ( g_current_tab == 3 )
                render_diagnostics_tab( group_width );
            else
            {
                ImGui::BeginGroup( );
                if ( g_current_tab == 0 ) render_aiming_column( group_width );
                else if ( g_current_tab == 1 ) render_esp_column( group_width );
                else render_theme_column( group_width );
                ImGui::EndGroup( );
                ImGui::SameLine( 0, 14 );
                ImGui::BeginGroup( );
                if ( g_current_tab == 0 ) render_aiming_status_column( group_width );
                else if ( g_current_tab == 1 ) { render_chams_column( group_width ); render_visual_settings_column( group_width ); }
                else render_options_column( group_width, g_overlay.vsync );
                ImGui::EndGroup( );
            }
        }
        ImGui::EndChild( );

        draw->AddLine( pos + ImVec2( 18, height - 38 ), pos + ImVec2( width - 18, height - 38 ), IM_COL32( 255, 255, 255, 18 ) );
        ImGui::SetCursorPos( ImVec2( 18, height - 28 ) );
        ImGui::TextDisabled( "RAVE  /  PRIVATE TEST BUILD" );
        ImGui::SetCursorPos( ImVec2( width - 163, height - 28 ) );
        ImGui::TextDisabled( "INSERT  toggle menu" );
        ImGui::End();
        ui::apply_accent( ui::accent_rgba, ui::accent_active_rgba );
    }
} // namespace menu
