#include "instance.hpp"

#include <cstdint>

std::string instance_t::get_name( ) const
{
    if ( !valid( ) )
        return "unknown";

    std::uint64_t name_container = 0;
    if ( !try_member( Offsets::Instance::NameContainer, name_container ) || !name_container )
        return "unknown";

    // The string lives at the container itself, not at container + 0x8.
    //
    // Measured on version-a6be0dc9d0dd480e: container + 0x0 yields "Head",
    // "HumanoidRootPart", "UpperTorso"; container + 0x8 yields an unreadable
    // length and fails. ClassDescriptor is a different structure and does use
    // + 0x8, which is why get_class_name below is correct as written and this
    // was not.
    //
    // The old offset did not merely return "unknown": it produced no name at all,
    // so every bone comparison failed. Only the aimbot's HumanoidRootPart path
    // worked, and only because it matched a bone by falling through to the first
    // primitive rather than by name.
    return read_string( name_container );
}

std::string instance_t::get_class_name( ) const
{
    if ( !valid( ) )
        return "unknown";

    std::uint64_t class_descriptor = 0;
    if ( !try_member( Offsets::Instance::ClassDescriptor, class_descriptor ) || !class_descriptor )
        return "unknown";

    std::uint64_t class_name = 0;
    if ( !g_memory.try_read( class_descriptor + 0x8, class_name ) || !class_name )
        return "unknown";

    return read_string( class_name );
}

std::vector< instance_t > instance_t::get_children( ) const
{
    std::vector< instance_t > children;

    if ( !valid( ) )
        return children;

    std::uint64_t container = 0;
    if ( !try_member( Offsets::Instance::ChildrenStart, container ) || !container )
        return children;

    const auto addresses = read_shared_addresses( container );

    children.reserve( addresses.size( ) );
    for ( const std::uint64_t addr : addresses )
        children.emplace_back( addr );

    return children;
}

instance_t instance_t::find_first_child( std::string_view name ) const
{
    for ( const auto& child : get_children( ) )
    {
        if ( child.get_name( ) == name )
            return child;
    }
    return instance_t{};
}

instance_t instance_t::find_first_child_of_class( std::string_view class_name ) const
{
    for ( const auto& child : get_children( ) )
    {
        if ( child.get_class_name( ) == class_name )
            return child;
    }
    return instance_t{};
}
