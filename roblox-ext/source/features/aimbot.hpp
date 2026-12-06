#ifndef aimbot_hpp
#define aimbot_hpp

#include <cstdint>
#include <string>

#include <framework/math.hpp>
#include <framework/roblox/visual_engine.hpp>

enum class aim_mode_t : int
{
    closest_to_mouse = 0,   // smallest screen-space distance from the cursor
    closest_to_player,      // smallest world-space distance from the local player
    lowest_health           // smallest remaining health fraction
};

enum class aim_bone_t : int
{
    head = 0,               // Head, falling back to HumanoidRootPart
    root,                   // HumanoidRootPart only
    nearest_bone            // whichever bone projects closest to the cursor
};

// Moves the real cursor onto a target on demand.
//
// Targeting reads the entity snapshot that the ESP already builds, so no extra
// memory walk is needed: the bones carry world positions, and the projection is
// the same one used for the boxes. The only writes this performs are to the
// cursor position through SetCursorPos, or relative mouse input in first person.
// Nothing in the target process is modified.
//
// Coordinate handling. The client window is not necessarily at the desktop
// origin and Roblox does not render into the whole client area: the render
// viewport that VisualEngine reports is the authority. Screen coordinates are
// therefore mapped as
//
//     screen = window_origin + viewport_origin + viewport_normalised * viewport_size
//
// rather than assuming the window rect equals the viewport rect. With a normal
// maximised window the two coincide; with letterboxing or a scaled client area
// they do not, and using the rect directly would aim off by the difference.
struct aimbot_t
{
    bool enabled = false;

    // Left mouse activates aiming. Third-person camera dragging pauses cursor aim;
    // first person uses relative movement around the center of the viewport.
    int activation_key = 1;  // VK_LBUTTON

    aim_mode_t mode = aim_mode_t::closest_to_mouse;
    aim_bone_t bone = aim_bone_t::head;

    // Circular gate in pixels around the cursor. Targets outside are ignored, so
    // flicking past someone does not lock onto them.
    float fov = 150.f;

    // Hard cutoff. The snapshot is refreshed every 1500 ms, so a stale bone
    // position is normal; aiming at something 2000 studs away on stale data is
    // not useful.
    float max_distance_studs = 1000.f;

    // How gradually the cursor travels to the bone.
    //
    // LOWER IS STRONGER. At 1 the cursor reaches the bone in a single frame; the
    // value is the number of approach steps the movement is spread over, so 5 is
    // a fast snap and 30 is a slow glide. Movement is relative, so every step is
    // a camera turn.
    //
    // The sense of the control is inverted relative to a conventional smoothing
    // slider on purpose: what a user adjusts here is how hard the aim pulls, and
    // "less smoothing" meaning "stronger aim" reads the way the label does.
    float smoothness = 8.f;

    // Values at or below this snap straight to the bone, with no approach at all.
    // A constant rather than a literal so the comparison in update() and the menu
    // slider's lower bound cannot drift apart.
    static constexpr float minimum_smoothness = 1.0f;

    // Which way along the ray from cursor to bone the cursor moves. 1.0 lands on
    // the bone. Roblox hitboxes are larger than the render mesh, so a value
    // below 1 leaves the cursor on the near edge.
    float bone_offset = 1.0f;

    bool draw_target_marker = true;
    bool draw_fov_circle = true;

    // Keeps the current target until it leaves the FOV, instead of re-picking
    // the closest one every frame. Prevents the cursor from oscillating between
    // two candidates of similar distance.
    bool sticky_aim = false;

    // Refuse to aim at an entity with no line of sight.
    //
    // Tested from the camera to the bone being targeted, so this answers the
    // question the aimbot actually asks. When the geometry cache has not
    // completed a pass the test reports blocked and no target is acquired, which
    // is the safe direction: aiming through a wall is worse than not aiming.
    bool visible_only = false;

    // Skip entities whose Humanoid reports zero or less health.
    //
    // A killed character keeps its Humanoid for a moment before the model is
    // removed, and aiming at it wastes the pull on something that cannot be hit.
    // The check is skipped entirely for an entity whose health could not be read,
    // so a transient failure does not make the aimbot stop working.
    bool ignore_dead = true;

    // Do not aim at entities on the same side as the local player.
    //
    // Off by default, and deliberately so: on a free-for-all server the whole
    // server is one side, so enabling this leaves no target at all. It is the
    // correct behaviour for the rule and the wrong default for play, which is why
    // the menu says what it will do rather than leaving it to be discovered.
    //
    // On a server that does expose teams the comparison is by Team instance, so
    // only genuine teammates are skipped.
    bool team_check = false;

    // The target carried across frames when sticky_aim is set.
    std::string sticky_target;

    // Diagnostics for the menu.
    std::string last_target;
    float last_fov_distance = 0.f;
    bool last_had_target = false;
    bool cursor_blocked_by_camera = false;
    bool last_first_person = false;

    // Counters for the last update, so a filter that is rejecting everything can
    // be told apart from a filter that is not running. Without these the two look
    // identical from outside: no target either way.
    int last_candidates_seen = 0;      // passed FOV and distance
    int last_candidates_visible = 0;   // passed the line-of-sight test
    bool last_visibility_ran = false;  // the test was reached for at least one bone

    [[nodiscard]] bool held( ) const noexcept;

    // Returns true when the cursor was moved this frame.
    bool update( const visual_engine_t::frame_t& frame );

    // The game's main window, or nullptr when it cannot be found.
    //
    // Enumerates the target process's windows, picking the largest visible one;
    // the client creates several helpers (systray, IME) that are not the render
    // window. The handle is cached and revalidated, and the enumeration repeats
    // at most twice a second.
    [[nodiscard]] static HWND find_game_window( );

    // True when the game window is the foreground window.
    //
    // Used to stop drawing and aiming when the user switches away. GetForegroundWindow
    // is checked against the game window rather than the overlay, because the
    // overlay never takes focus by design.
    [[nodiscard]] static bool game_is_foreground( );
};

inline aimbot_t aimbot{};

#endif  // aimbot_hpp
