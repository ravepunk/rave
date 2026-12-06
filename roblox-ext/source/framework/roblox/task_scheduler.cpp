#include <framework/roblox/task_scheduler.hpp>

#include <framework/globals.hpp>
#include <framework/memory/memory.hpp>

std::string job_t::get_name( ) const
{
    if ( !valid( ) )
        return "unknown";

    return read_string( address + Offsets::TaskScheduler::JobName );
}

bool task_scheduler_t::is_loaded( ) const
{
    if ( !valid( ) )
        return false;

    std::uint64_t container = 0;
    if ( !try_member( Offsets::TaskScheduler::JobStart, container ) || !container )
        return false;

    // A single read of the vector header is enough: empty() already establishes
    // that the range is non-degenerate. The previous version followed that with a
    // second dereference of vec.first, which could fault if the container was
    // freed between the two reads.
    vector_t vec{};
    if ( !g_memory.try_read( container, vec ) )
        return false;

    return !vec.empty( );
}

std::vector< job_t > task_scheduler_t::get_jobs( ) const
{
    std::vector< job_t > jobs;

    if ( !valid( ) )
        return jobs;

    std::uint64_t container = 0;
    if ( !try_member( Offsets::TaskScheduler::JobStart, container ) || !container )
        return jobs;

    const auto addresses = read_shared_addresses( container, 512 );

    jobs.reserve( addresses.size( ) );
    for ( const std::uint64_t addr : addresses )
        jobs.emplace_back( addr );

    return jobs;
}

std::uint64_t task_scheduler_t::find_first_job( std::string_view name ) const
{
    for ( const auto& entry : get_jobs( ) )
    {
        if ( entry.get_name( ) == name )
            return entry.address;
    }

    return 0;
}
