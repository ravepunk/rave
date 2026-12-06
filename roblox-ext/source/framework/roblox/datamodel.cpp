#include "datamodel.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

#include <framework/globals.hpp>
#include <framework/roblox/offsets_verify.hpp>

namespace
{
    inline std::atomic_bool g_datamodel_running{ false };
    constexpr const char* roblox_process = "RobloxPlayerBeta.exe";

    // Guards g_worker itself, not game state. game_state has its own mutex.
    inline std::mutex g_lifecycle_mutex;
    inline std::condition_variable g_wake;
    inline std::thread g_worker;

    // Re-resolving the version on every 500 ms pass would re-snapshot the module
    // list for no reason; the client version only changes on restart.
    void ensure_handle( std::int32_t pid )
    {
        if ( g_memory.pid == pid && g_memory.valid( ) )
            return;

        g_memory.close( );
        g_memory.pid = pid;
        g_memory.handle = OpenProcess( PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION | PROCESS_QUERY_INFORMATION, FALSE, static_cast< DWORD >( pid ) );
        g_memory.base = get_image_base_from_pid( pid );

        if ( !g_memory.valid( ) )
            return;

        const std::string path = get_module_path_from_pid( pid, std::string_view{} );
        const auto result = offsets_verify::check( path );
        game_state::write_version( result );
    }
}  // namespace

std::uint64_t datamodel_t::get_place_id( ) const
{
    // DataModel.PlaceId is 0 in the current dump, meaning the dumper could not
    // resolve the field. Reading through the placeholder offset would return
    // whatever sits at the struct start, so the accessor reports "unknown"
    // instead of a wrong place id.
    if constexpr ( Offsets::DataModel::PlaceId == 0 )
        return 0;
    else
        return get_member< std::uint64_t >( Offsets::DataModel::PlaceId );
}

std::uint64_t datamodel_t::get_creator_id( ) const
{
    if constexpr ( Offsets::DataModel::CreatorId == 0 )
        return 0;
    else
        return get_member< std::uint64_t >( Offsets::DataModel::CreatorId );
}

std::uint64_t datamodel_t::get_job_id( ) const
{
    return get_member< std::uint64_t >( Offsets::DataModel::JobId );
}

std::uint64_t datamodel_t::get_game_id( ) const
{
    if constexpr ( Offsets::DataModel::GameId == 0 )
        return 0;
    else
        return get_member< std::uint64_t >( Offsets::DataModel::GameId );
}

bool datamodel_t::is_game_loaded( ) const
{
    if ( !valid( ) )
        return false;

    // The field at GameLoaded is not a bool in this build: it reads 15 rather
    // than 0 or 1, so a bool read would be true for any nonzero byte and a
    // comparison to 1 would be false. Presence of a Workspace is the reliable
    // signal that the DataModel is populated, which is the question this is
    // actually being asked.
    std::uint64_t workspace = 0;
    if ( !g_memory.try_read( address + Offsets::DataModel::Workspace, workspace ) )
        return false;

    return workspace != 0;
}

bool datamodel_t::is_in_game( ) const
{
    // PlaceId is unavailable in this dump. When it resolves, both fields are
    // checked; until then a populated Workspace is the whole test.
    if constexpr ( Offsets::DataModel::PlaceId == 0 )
        return is_game_loaded( );
    else
        return is_game_loaded( ) && get_place_id( ) != 0;
}

datamodel_t datamodel_t::get( )
{
    // There are two DataModel roots in the process and they are not the same
    // object:
    //
    //   base + FakeDataModel::Pointer  ->  +RealDataModel
    //   VisualEngine + FakeDataModel   ->  +RealDataModel
    //
    // The global slot is stale. Measured on version-a6be0dc9d0dd480e with a game
    // loaded: the global path yields a DataModel whose Workspace, ChildrenStart
    // and name are all unpopulated (ChildrenStart reads 0, so the instance tree
    // is empty), while the VisualEngine path yields a live one with a populated
    // Workspace and 150 children. Reading the global slot is what made "attach"
    // report "waiting" indefinitely while the VisualEngine and the camera both
    // resolved normally.
    //
    // The VisualEngine path is tried first. The global path stays as a fallback
    // for builds where the field is absent or the engine has not been created
    // yet, and every step validates the result rather than trusting it.
    const auto looks_alive = []( std::uint64_t address ) -> bool
    {
        if ( !address )
            return false;

        // A live DataModel has a Workspace. Probing one field is enough to tell
        // the two roots apart without walking the tree.
        std::uint64_t workspace = 0;
        if ( !g_memory.try_read( address + Offsets::DataModel::Workspace, workspace ) )
            return false;

        return workspace != 0;
    };

    // Path 1: through the VisualEngine.
    {
        std::uint64_t engine = 0;
        if ( g_memory.try_read( g_memory.base + Offsets::VisualEngine::Pointer, engine ) && engine )
        {
            std::uint64_t fake = 0;
            if ( g_memory.try_read( engine + Offsets::VisualEngine::FakeDataModel, fake ) && fake )
            {
                std::uint64_t real = 0;
                if ( g_memory.try_read( fake + Offsets::FakeDataModel::RealDataModel, real ) && looks_alive( real ) )
                    return datamodel_t( real );
            }
        }
    }

    // Path 2: the standalone global slot.
    {
        std::uint64_t fake = 0;
        if ( g_memory.try_read( g_memory.base + Offsets::FakeDataModel::Pointer, fake ) && fake )
        {
            std::uint64_t real = 0;
            if ( g_memory.try_read( fake + Offsets::FakeDataModel::RealDataModel, real ) && looks_alive( real ) )
                return datamodel_t( real );
        }
    }

    return datamodel_t{};
}

void datamodel_t::tick( )
{
    {
        std::unique_lock lock( g_lifecycle_mutex );
        if ( g_worker.joinable( ) )
            return;

        g_datamodel_running.store( true );
    }

    g_worker = std::thread(
        []( )
        {
            // Interruptible wait: stop() notifies, so shutdown returns at once
            // instead of blocking for up to 500 ms per poll.
            while ( true )
            {
                {
                    std::unique_lock lock( g_lifecycle_mutex );
                    if ( g_wake.wait_for( lock, std::chrono::milliseconds( 500 ), []( ) { return !g_datamodel_running.load( ); } ) )
                        break;
                }

                const auto pid = get_pid_by_name( roblox_process );
                if ( !pid )
                    continue;

                ensure_handle( pid );

                if ( !g_memory.valid( ) )
                    continue;

                // Stale offsets produce STATUS_ACCESS_VIOLATION on the very first
                // dereference. Skip the scan rather than filling the cache with
                // reads that cannot succeed; the overlay reports the mismatch.
                if ( game_state::offsets_mismatched( ) )
                    continue;

                const auto current = datamodel_t::get( );
                if ( !current.valid( ) )
                    continue;

                const auto previous = game_state::read( );
                if ( previous.players.valid( ) && current.address == previous.datamodel.address )
                    continue;

                const auto players = current.find_first_child_of_class( "Players" );
                if ( !players.valid( ) )
                    continue;

                std::uint64_t local = 0;
                const bool have_local = g_memory.try_read( players.address + Offsets::Player::LocalPlayer, local );

                // A failed read leaves local at 0, which produces an invalid
                // instance. Publishing that would make the Players container look
                // resolved while the local player is missing, so the target is
                // only written once the read succeeds.
                if ( have_local && local != 0 )
                    game_state::write_target( current, players, instance_t( local ), current.address );
            }
        } );
}

void datamodel_t::stop( )
{
    {
        std::unique_lock lock( g_lifecycle_mutex );
        if ( !g_worker.joinable( ) )
            return;

        g_datamodel_running.store( false );
    }

    g_wake.notify_all( );

    // Joined, not detached. This thread owns g_memory's handle lifecycle: it
    // calls OpenProcess and close(). Letting it outlive main() means it can be
    // inside ensure_handle() while the memory_t destructor runs, closing the
    // handle the thread is about to use.
    g_worker.join( );
}
