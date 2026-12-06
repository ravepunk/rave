#ifndef globals_hpp
#define globals_hpp

#include <cstdint>
#include <shared_mutex>
#include <string>

#include <framework/math.hpp>
#include <framework/roblox/datamodel.hpp>
#include <framework/roblox/offsets_verify.hpp>

// The render thread reads game state while the datamodel and cache threads write
// it. Every field below is guarded by g_game_mutex; take a shared lock for reads
// and a unique lock for writes. Reading through game_state::read()/write() keeps
// that discipline in one place instead of scattering locks across call sites.
struct game_t
{
    std::uint64_t last_datamodel = 0;
    datamodel_t datamodel{};
    instance_t local_player{};
    instance_t players{};

    matrix4 view_matrix{};
    vector2 dimensions{};
    vector3 camera_position{};

    // Diagnostics surfaced in the overlay so a broken pipeline is visible
    // instead of showing as an empty screen.
    std::string status_line;
    offsets_verify::result_t version{};
};

inline game_t game{};
inline std::shared_mutex g_game_mutex;

namespace game_state
{
    // Copy of the fields the renderer needs, taken under one shared lock. The
    // renderer works from this snapshot for the whole frame.
    struct snapshot_t
    {
        bool has_datamodel = false;
        bool has_local_player = false;
        instance_t datamodel{};
        instance_t local_player{};
        instance_t players{};
        matrix4 view_matrix{};
        vector2 dimensions{};
        vector3 camera_position{};

        // Version check result, so a caller can report it without re-reading the
        // global under a second lock.
        offsets_verify::result_t version{};
    };

    [[nodiscard]] inline snapshot_t read( )
    {
        std::shared_lock lock( g_game_mutex );

        snapshot_t snap{};
        snap.has_datamodel = game.datamodel.valid( );
        snap.has_local_player = game.local_player.valid( );
        snap.datamodel = game.datamodel;
        snap.local_player = game.local_player;
        snap.players = game.players;
        snap.view_matrix = game.view_matrix;
        snap.dimensions = game.dimensions;
        snap.camera_position = game.camera_position;
        snap.version = game.version;
        return snap;
    }

    // Writes the per-frame view data. Called once per frame by the renderer
    // before drawing, never from the worker threads.
    inline void write_view( const matrix4& view, const vector2& dims )
    {
        std::unique_lock lock( g_game_mutex );
        game.view_matrix = view;
        game.dimensions = dims;
    }

    inline void write_camera( const vector3& position )
    {
        std::unique_lock lock( g_game_mutex );
        game.camera_position = position;
    }

    inline void write_target(
        const datamodel_t& datamodel,
        const instance_t& players,
        const instance_t& local_player,
        std::uint64_t datamodel_address )
    {
        std::unique_lock lock( g_game_mutex );
        game.datamodel = datamodel;
        game.players = players;
        game.local_player = local_player;
        game.last_datamodel = datamodel_address;
    }

    inline void write_version( const offsets_verify::result_t& result )
    {
        std::unique_lock lock( g_game_mutex );
        game.version = result;
        game.status_line = offsets_verify::describe( result );
    }

    // True when the offsets match the running client. The renderer checks this
    // before touching entity memory.
    [[nodiscard]] inline bool offsets_ok( )
    {
        std::shared_lock lock( g_game_mutex );
        return game.version.ok;
    }

    // True when a version was read and it does not match. An unreadable version
    // is deliberately not a mismatch: the path may be unavailable while the
    // client is still starting, and refusing to scan then would be wrong.
    [[nodiscard]] inline bool offsets_mismatched( )
    {
        std::shared_lock lock( g_game_mutex );
        return game.version.found && !game.version.ok;
    }
}  // namespace game_state

#endif  // globals_hpp
