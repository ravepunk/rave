#include "entities.hpp"

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

#include <framework/roblox/offsets_verify.hpp>

namespace
{
    inline std::vector< entity_t > g_entities;
    inline std::shared_mutex g_mutex;
    inline std::atomic_bool g_running{ false };

    // Guards g_worker itself, not the cache contents. The worker takes g_mutex
    // only while it publishes a fresh snapshot.
    inline std::mutex g_lifecycle_mutex;
    inline std::condition_variable g_wake;
    inline std::thread g_worker;

    [[nodiscard]] bool is_valid_part( const instance_t& part )
    {
        const std::string class_name = part.get_class_name( );
        return class_name == "Part" || class_name == "MeshPart";
    }

    // Parts worth drawing. R15 characters expose ~15 parts; the cap stops a
    // malformed child list from turning one entity into thousands of reads.
    constexpr std::size_t max_bones_per_entity = 64;
}  // namespace

void cache::update( )
{
    if ( game_state::offsets_mismatched( ) )
    {
        std::unique_lock lock( g_mutex );
        g_entities.clear( );
        return;
    }

    const auto state = game_state::read( );
    if ( !state.players.valid( ) )
    {
        std::unique_lock lock( g_mutex );
        g_entities.clear( );
        return;
    }

    const std::vector< instance_t > players = state.players.get_children( );

    // --- team resolution ---------------------------------------------------
    //
    // The server's team structure is read once per pass, before the players are
    // walked, because it is a property of the server rather than of each player.
    //
    // Measured on this client: the Players service holds no Team instance, and no
    // field of the Player object points at one. A scan of every eight-byte offset
    // from 0x100 to 0x1000 across fourteen players found no shared instance
    // pointer -- only configuration constants repeated in each copy of the object.
    //
    // The rule for a server with no teams is that the whole server is one side.
    // That is what `server_is_teamless` records, and it is what makes the team
    // filter treat every player as friendly on a free-for-all server.
    bool server_is_teamless = true;

    for ( const auto& child : players )
    {
        if ( child.get_class_name( ) == "Team" )
        {
            server_is_teamless = false;
            break;
        }
    }

    std::vector< entity_t > fresh;
    fresh.reserve( players.size( ) );

    for ( const auto& player : players )
    {
        std::uint64_t model_addr = 0;
        if ( !g_memory.try_read( player.address + Offsets::Player::ModelInstance, model_addr ) || !model_addr )
            continue;

        const instance_t model( model_addr );
        const std::vector< instance_t > parts = model.get_children( );

        entity_t entity{};
        entity.bones.reserve( parts.size( ) < max_bones_per_entity ? parts.size( ) : max_bones_per_entity );

        for ( const auto& part : parts )
        {
            if ( entity.bones.size( ) >= max_bones_per_entity )
                break;

            if ( !is_valid_part( part ) )
                continue;

            std::uint64_t primitive = 0;
            if ( !g_memory.try_read( part.address + Offsets::BasePart::Primitive, primitive ) || !primitive )
                continue;

            bone_t bone{};
            bone.key = part.get_name( );
            bone.primitive = primitive;

            entity.bones.emplace_back( std::move( bone ) );
        }

        if ( entity.bones.empty( ) )
            continue;

        std::uint64_t humanoid = 0;
        const auto humanoid_instance = model.find_first_child_of_class( "Humanoid" );
        if ( humanoid_instance.valid( ) )
            humanoid = humanoid_instance.address;

        entity.humanoid = humanoid;
        entity.name = player.get_name( );
        entity.self = ( player.address == state.local_player.address );

        // Health.
        //
        // Both fields are required: a Health without a MaxHealth cannot be turned
        // into a ratio, and MaxHealth is what distinguishes a character at zero
        // from a read that failed.
        if ( humanoid )
        {
            float health = 0.0f;
            float max_health = 0.0f;

            const bool have_health = g_memory.try_read( humanoid + Offsets::Humanoid::Health, health );
            const bool have_max = g_memory.try_read( humanoid + Offsets::Humanoid::MaxHealth, max_health );

            // A finite MaxHealth above zero is the marker of a live Humanoid. The
            // bound rejects a misread pointer that happened to land on a plausible
            // float.
            if ( have_health && have_max && std::isfinite( health ) && std::isfinite( max_health ) && max_health > 0.0f &&
                 max_health < 100000.0f )
            {
                entity.health = health;
                entity.max_health = max_health;
                entity.health_valid = true;

                // A character that has just died keeps its Humanoid for a moment
                // with Health at zero, which is the state the aimbot must not lock
                // onto.
                entity.dead = health <= 0.0f;
            }
        }

        // Body colour is not read here.
        //
        // The colour a character is painted with lives on the BodyColors object,
        // not on a primitive: the offset table has no Primitive::Color, and the
        // game stores it as a Color3 member of a separate instance. Reading it
        // needs that instance's offset measured first, so the field stays at its
        // default and the team option reports itself as unavailable rather than
        // comparing a value it never obtained.

        // Team.
        //
        // On a server with teams the Player carries a Team reference; on this
        // client it does not, and the server is treated as a single side.
        //
        // `team_id` is the Team instance's address when there is one, and a fixed
        // non-zero marker when the server has no teams. Zero is reserved for "not
        // resolved", so an unreadable Player is never mistaken for a teammate.
        constexpr std::uint64_t teamless_server_id = 1;

        entity.team_id = server_is_teamless ? teamless_server_id : 0;
        entity.team_resolved = server_is_teamless;

        if ( !server_is_teamless )
        {
            std::uint64_t team = 0;
            if ( g_memory.try_read( player.address + Offsets::Player::Team, team ) && team )
            {
                entity.team_id = team;
                entity.team_resolved = true;
            }
        }

        fresh.emplace_back( std::move( entity ) );
    }

    // The local player's team, which every other entity is compared against.
    //
    // Resolved after the walk rather than inside it: the local player may appear
    // at any position in the child list, so the comparison needs the whole set
    // first.
    {
        std::uint64_t local_team = 0;
        bool local_team_known = false;

        for ( const auto& entity : fresh )
        {
            if ( !entity.self )
                continue;

            local_team = entity.team_id;
            local_team_known = entity.team_resolved;
            break;
        }

        if ( local_team_known )
        {
            for ( auto& entity : fresh )
                entity.teammate = entity.team_resolved && entity.team_id == local_team;
        }
    }

    {
        std::unique_lock lock( g_mutex );
        g_entities = std::move( fresh );
    }
}

void cache::tick( )
{
    {
        std::unique_lock lock( g_lifecycle_mutex );
        if ( g_worker.joinable( ) )
            return;

        g_running.store( true );
    }

    g_worker = std::thread(
        []( )
        {
            // The wait is interruptible: stop() notifies, so shutdown does not
            // block for the full polling interval. A plain sleep_for here would
            // make join() take up to 1500 ms.
            while ( true )
            {
                {
                    std::unique_lock lock( g_lifecycle_mutex );
                    if ( g_wake.wait_for( lock, std::chrono::milliseconds( 1500 ), []( ) { return !g_running.load( ); } ) )
                        break;
                }

                update( );
            }
        } );
}

void cache::stop( )
{
    {
        std::unique_lock lock( g_lifecycle_mutex );
        if ( !g_worker.joinable( ) )
            return;

        g_running.store( false );
    }

    g_wake.notify_all( );

    // Joined, not detached. A detached thread can still be inside update(),
    // dereferencing g_memory, while main() runs the memory_t destructor and
    // closes the target handle underneath it.
    g_worker.join( );

    std::unique_lock lock( g_mutex );
    g_entities.clear( );
}

std::vector< entity_t > cache::get_snapshot( )
{
    std::shared_lock lock( g_mutex );
    return g_entities;
}
