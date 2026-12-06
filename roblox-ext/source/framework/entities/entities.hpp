#ifndef entities_hpp
#define entities_hpp

#include <atomic>
#include <shared_mutex>
#include <string>
#include <vector>

#include <framework/globals.hpp>

struct bone_t
{
    std::string key;
    std::uint64_t primitive = 0;
};

struct entity_t
{
    bool self = false;
    std::string name;
    std::uint64_t humanoid = 0;
    std::vector< bone_t > bones;

    // --- health ---------------------------------------------------------
    //
    // Read from Humanoid+Health and Humanoid+MaxHealth. Measured on this client:
    // nine players in a live server all read 100.0 / 100.0, which is what a
    // healthy character carries. The offsets are Health 0x184 and MaxHealth 0x1A0.
    //
    // `health_valid` is false when either read failed, which is different from a
    // character at zero health: a dead player reads 0.0 successfully, and treating
    // an unreadable humanoid as dead would hide every entity on a transient read
    // failure.
    float health = 0.0f;
    float max_health = 0.0f;
    bool health_valid = false;

    // True when health is known and at or below zero. A character that has just
    // died keeps its Humanoid for a moment, so this is the state the aimbot must
    // not lock onto.
    bool dead = false;

    // --- team -----------------------------------------------------------
    //
    // Resolved by reading Player.Team, which is an instance reference. Measured on
    // this client: the Team member reads zero and the Players service holds no Team
    // instance, because the game is free-for-all.
    //
    // The rule for a server with no teams is that everyone is on one side. That is
    // what team_id encodes: a server without teams reports a single shared id, so
    // every player compares equal to every other and the team filter treats the
    // whole server as friendly. A server with teams reports the Team instance's
    // address, so players on different teams differ.
    //
    // Zero means "not resolved". It is distinct from the shared id for a
    // teamless server, so an unreadable Player is never silently counted as a
    // teammate.
    std::uint64_t team_id = 0;
    bool team_resolved = false;

    // True when this entity is on the same side as the local player, by the rule
    // above. Only meaningful when team_resolved is true.
    bool teammate = false;
};

namespace cache
{
    void update( );
    void tick( );
    void stop( );

    [[nodiscard]] std::vector< entity_t > get_snapshot( );
}  // namespace cache

#endif  // entities_hpp
