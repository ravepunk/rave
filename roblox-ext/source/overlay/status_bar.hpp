#ifndef status_bar_hpp
#define status_bar_hpp

#include <cstdint>

#include <imgui.h>

#include <framework/roblox/visual_engine.hpp>

// Status bar: a rounded dark strip showing how the client and the overlay are
// doing.
//
// Every value shown is measured. Nothing is a placeholder that looks like a
// reading:
//
//   name        the build tag, static
//   fps         frames per second, measured from the wall clock between frames
//   timer       elapsed since the overlay attached
//   place       DataModel PlaceVersion, read from the client
//   ping        NOT AVAILABLE -- see below
//   region      NOT AVAILABLE -- see below
//
// Ping and region have no source. Measured on version-a6be0dc9d0dd480e:
//
//   * No latency field exists in the DataModel or the Workspace. A scan of both
//     for any value in a 1..2000 range found only constants that repeated across
//     samples five seconds apart.
//
//   * DataModel+0x5a0, which the offset table calls ServerIP, points at a network
//     configuration structure, not an address. The only routable values inside it
//     are four consecutive 1.1.1.1 entries, which is Cloudflare's resolver: a DNS
//     list, not the game server.
//
//   * No service among the DataModel's seventy-odd children mentions network,
//     ping, server or region in either its name or its class.
//
//   * PlaceVersion, by contrast, reads 1232, a value that matches the place.
//
// The two unavailable items are kept in the model and rendered as "--" with the
// entry greyed, so the layout is final and enabling them later is a matter of
// supplying the value. They are never filled with a stand-in number: a status
// bar that reports a fabricated ping is worse than one that reports none,
// because the reader cannot tell the difference.
struct status_bar_t
{
    bool enabled = true;

    // Where the bar sits. Fixed positions rather than free dragging: the bar is
    // a readout, and a movable one would need its position persisted and would
    // drift onto whatever it was meant to sit beside.
    enum class position_t
    {
        top_left = 0,
        top_centre,
        top_right,
        bottom_left,
        bottom_centre,
        bottom_right,
    };

    position_t position = position_t::top_left;

    // Margin from the screen edges, in pixels.
    float margin = 16.0f;

    // Per-item visibility. The user chooses what the bar shows.
    bool show_name = true;
    bool show_fps = true;
    bool show_timer = true;
    bool show_place = true;
    bool show_ping = false;     // never available; see the note above
    bool show_region = false;   // never available; see the note above

    // Opacity of the strip behind the text, 0..1.
    float background_opacity = 0.85f;

    // Accent for the name and the icons. Kept separate from the menu accent so
    // the bar can stay readable when the menu is themed differently.
    float accent[ 4 ] = { 0.855f, 0.278f, 0.478f, 1.0f };

    // --- measured state, written by tick -------------------------------

    // Frames per second, smoothed over a short window. A raw per-frame figure
    // flickers between values that differ by tens, which reads as noise.
    float fps = 0.0f;

    // Seconds since the overlay attached.
    double session_seconds = 0.0;

    // PlaceVersion, or 0 when it could not be read.
    std::uint32_t place_version = 0;
    bool place_version_valid = false;

    // True when the geometry cache has published at least one pass. Shown as a
    // small indicator, because line-of-sight results mean nothing before it.
    bool geometry_ready = false;

    // Feeds the frame-time average. Call once per frame with the frame's delta in
    // seconds.
    void tick( float delta_seconds );

    // Reads PlaceVersion from the client. Cheap enough to run per frame; called
    // from render only while the item is visible.
    void refresh_place_version( );

    // Draws the bar. No-op when disabled or when no item is visible.
    void render( ) const;

    // Width the bar would occupy, for positioning. Computed from the enabled
    // items so the bar is only as wide as its content.
    [[nodiscard]] float measure_width( ) const;

    // True when at least one item is enabled.
    [[nodiscard]] bool any_item( ) const noexcept;
};

inline status_bar_t status_bar{};

#endif  // status_bar_hpp
