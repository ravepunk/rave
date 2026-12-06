#ifndef menu_hpp
#define menu_hpp

#include <string>

// Floating navigation, rounded cards and a status dock inspired by the supplied
// Clean Imgui Menu. Each control operates on the existing application state.
namespace menu
{
    void render( );

    // Clears the per-widget animation state. Called on shutdown so a re-opened
    // menu does not start from a stale colour.
    void reset( );

    // Collects the full diagnostic state as text: target, version, syscall
    // resolution, memory counters, scene, aimbot, visuals and environment.
    //
    // Shared by the "Copy diagnostics" button and by --probe, so the clipboard
    // and the console can never disagree about what the program thinks its state
    // is. Building the string is cheap and reading it is side-effect free.
    [[nodiscard]] std::string build_diagnostics_report( );

    // How many distinct sides the current server has, from the team ids resolved
    // in the entity cache.
    //
    // One means the whole server is a single side, which is what a free-for-all
    // reports. The count is what the team option shows, so the user can tell a
    // filter that is inert from one that is working.
    [[nodiscard]] std::size_t team_count( );
}  // namespace menu

#endif  // menu_hpp
