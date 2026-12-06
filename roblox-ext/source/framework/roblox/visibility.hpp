#ifndef visibility_hpp
#define visibility_hpp

#include <array>
#include <atomic>
#include <cstdint>
#include <shared_mutex>
#include <vector>

#include <framework/math.hpp>

// Visibility tests against the world's collision geometry.
//
// The overlay is 2D and has no depth information, so knowing whether a wall is
// between the camera and a bone means testing a ray against the game's own
// geometry. That geometry is reachable by reading memory.
//
// The chain, from the offset table for version-a6be0dc9d0dd480e:
//
//   DataModel + 0x168   Workspace
//   Workspace + 0x408   World
//   World     + 0x298   inline vector header: begin, end, capacity
//
// Primitive pointers live in [begin, end), not in the header's surrounding
// memory. The range is validated and bounded before each collection pass.
//// The walk itself is expensive -- a full pass costs 11 ms, almost all of it
// deserialising primitives -- so it runs on its own thread and publishes a flat
// array of oriented boxes. Ray tests then run against that array, which is local
// memory: a thousand rays against 238 boxes measures below the timer's
// resolution.
//
// The geometry is static in practice -- walls do not move -- so a 500 ms refresh
// is generous and the raycast always has fresh-enough data.
namespace visibility
{
    // One oriented box, in world space.
    struct box_t
    {
        std::array< float, 9 > rotation{};   // row-major 3x3
        vector3 position{};
        vector3 half_size{};

        // Address of the primitive this box came from. Kept so a caller can
        // exclude the parts of the entity being tested: the container holds
        // character primitives alongside world geometry.
        std::uint64_t primitive = 0;
    };

    // Starts and stops the refresh thread. stop() joins, for the same reason the
    // other workers do: this thread owns a handle into the target process and
    // must not outlive main().
    void start( );
    void stop( );

    // Number of boxes currently cached. Zero can mean no eligible geometry or no
    // completed pass; use last_stage() to distinguish those cases.
    [[nodiscard]] std::size_t box_count( );

    // True when a straight line from `from` to `to` is unobstructed.
    //
    // `ignore` lists primitives that must not count as occluders. The container
    // the boxes come from holds the character primitives as well as the world's
    // geometry: measured, 3 of 263 boxes belonged to the local player, and a ray
    // from the camera to that player's own bones struck them. Without an ignore
    // list every entity occludes itself and nothing ever reads as visible.
    //
    // Callers pass the primitives of the entity being tested. An empty list means
    // nothing is excluded, which is correct for a ray that does not target a
    // character.
    //
    // Returns false when no geometry is cached yet, so a caller that treats
    // "visible" as permission to act does not act on no data. Callers that want
    // to distinguish "blocked" from "unknown" should check box_count first.
    [[nodiscard]] bool is_visible( const vector3& from, const vector3& to, const std::vector< std::uint64_t >& ignore = {} );

    // Text describing how far the last collection pass got. A count of zero has
    // several causes and they need different fixes; this distinguishes them.
    [[nodiscard]] const char* last_stage( );

    // Copies the current box set. Used by tests and by the diagnostics report.
    [[nodiscard]] std::vector< box_t > snapshot( );
}  // namespace visibility

#endif  // visibility_hpp

