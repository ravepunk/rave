#include "visibility.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>

#include <framework/globals.hpp>
#include <framework/offsets.hpp>

namespace
{
    // World::Primitives contains an inline vector header (begin/end/capacity),
    // not an inline array of primitive pointers. Verified on the live client.
    constexpr std::size_t maximum_primitives = 1 << 20;
    struct primitive_range_t
    {
        std::uint64_t begin = 0;
        std::uint64_t end = 0;
        std::uint64_t capacity = 0;
    };
    // A primitive is only worth testing if it can actually occlude. Decorative
    // parts and tiny props would add cost and produce false occlusion on a
    // near-miss, so the filter keeps collidable primitives with a meaningful
    // extent.
    constexpr float minimum_occluder_size = 2.0f;

    // Upper bound on an occluder's extent, in studs.
    //
    // The world container holds terrain and skybox geometry alongside walls. A
    // measured slab was 2044 x 252 x 2044 centred on the origin, which contains
    // the camera and therefore intersects every ray: with it in the set, nothing
    // in the game is ever visible. 512 studs is larger than any wall and far
    // below a terrain slab.
    constexpr float maximum_occluder_size = 512.0f;

    // CanCollide lives in the primitive flag byte.
    constexpr std::uint8_t flag_can_collide = 0x08;

    // Distance between the rotation and the size fields, read in one transfer.
    constexpr std::uint64_t primitive_block_start = Offsets::Primitive::Rotation;
    constexpr std::uint64_t primitive_block_size = Offsets::Primitive::Size - Offsets::Primitive::Rotation + 12;

    std::vector< visibility::box_t > g_boxes;
    std::shared_mutex g_mutex;

    std::atomic_bool g_running{ false };
    std::mutex g_lifecycle_mutex;
    std::condition_variable g_wake;
    std::thread g_worker;

    std::atomic<std::size_t> g_box_count{ 0 };

    // Why the last pass produced what it did.
    //
    // A count of zero has several causes -- no handle, no DataModel, no Workspace,
    // no container, an unreadable slot array, or a filter that rejected everything
    // -- and they need different fixes. Without this the report shows a bare zero
    // and every cause looks identical.
    enum class stage_t
    {
        none = 0,
        no_memory,
        no_datamodel,
        no_workspace,
        no_world,
        no_slots,
        invalid_range,
        collected,
    };

    std::atomic< stage_t > g_stage{ stage_t::none };
    std::atomic<std::size_t > g_slots_scanned{ 0 };

    // Reads the whole spatial hash, keeps the entries that can occlude, and
    // returns them as flat boxes. Runs on the refresh thread.
    void collect_boxes( std::vector< visibility::box_t >& out )
    {
        out.clear( );
        g_slots_scanned.store( 0, std::memory_order_relaxed );

        if ( !g_memory.valid( ) )
        {
            g_stage.store( stage_t::no_memory, std::memory_order_relaxed );
            return;
        }

        const auto state = game_state::read( );
        if ( !state.datamodel.valid( ) )
        {
            g_stage.store( stage_t::no_datamodel, std::memory_order_relaxed );
            return;
        }

        std::uint64_t workspace = 0;
        if ( !g_memory.try_read( state.datamodel.address + Offsets::DataModel::Workspace, workspace ) || !workspace )
        {
            g_stage.store( stage_t::no_workspace, std::memory_order_relaxed );
            return;
        }

        std::uint64_t world = 0;
        if ( !g_memory.try_read( workspace + Offsets::Workspace::World, world ) || !world )
        {
            g_stage.store( stage_t::no_world, std::memory_order_relaxed );
            return;
        }

        primitive_range_t range{};
        if ( !g_memory.try_read( world + Offsets::World::Primitives, range ) )
        {
            g_stage.store( stage_t::no_slots, std::memory_order_relaxed );
            return;
        }

        // Check ordering before subtracting: malformed or changing metadata
        // must never turn into an unbounded allocation/read.
        if ( range.begin > range.end || range.end > range.capacity ||
             ( range.capacity - range.begin ) / sizeof( std::uint64_t ) > maximum_primitives ||
             range.begin % sizeof( std::uint64_t ) != 0 ||
             range.end % sizeof( std::uint64_t ) != 0 ||
             range.capacity % sizeof( std::uint64_t ) != 0 ||
             ( range.capacity != 0 && range.begin < 0x10000 ) )
        {
            g_stage.store( stage_t::invalid_range, std::memory_order_relaxed );
            return;
        }

        const auto count = static_cast< std::size_t >( ( range.end - range.begin ) / sizeof( std::uint64_t ) );
        std::vector< std::uint64_t > slots( count );
        if ( count != 0 && !g_memory.read_buffer( range.begin, slots.data( ), count * sizeof( std::uint64_t ) ) )
        {
            g_stage.store( stage_t::no_slots, std::memory_order_relaxed );
            return;
        }
        g_slots_scanned.store( slots.size( ), std::memory_order_relaxed );

        // Reading a primitive in one block rather than field by field is what the
        // cost measurement settled on: 238 filtered reads of 288 bytes took
        // 0.26 ms, against 7.7 ms for 1278 scattered reads.
        std::vector< std::uint8_t > block( static_cast< std::size_t >( primitive_block_size ) );

        out.reserve( 512 );

        for ( const std::uint64_t address : slots )
        {
            if ( !address || address < 0x10000 )
                continue;

            if ( !g_memory.read_buffer( address + primitive_block_start, block.data( ), block.size( ) ) )
                continue;

            visibility::box_t box{};

            // The block starts at Rotation, so the field offsets are relative.
            const std::size_t position_offset = static_cast< std::size_t >( Offsets::Primitive::Position - primitive_block_start );
            const std::size_t size_offset = static_cast< std::size_t >( Offsets::Primitive::Size - primitive_block_start );

            std::memcpy( box.rotation.data( ), block.data( ), sizeof( float ) * 9 );
            std::memcpy( &box.position, block.data( ) + position_offset, sizeof( vector3 ) );

            vector3 full_size{};
            std::memcpy( &full_size, block.data( ) + size_offset, sizeof( vector3 ) );

            // Reject anything that is not finite geometry. A misread pointer
            // landing here would otherwise poison every ray test.
            bool sane = true;
            const float components[ 6 ] = { box.position.x, box.position.y, box.position.z, full_size.x, full_size.y, full_size.z };

            for ( const float value : components )
            {
                if ( !std::isfinite( value ) || std::fabs( value ) > 100000.0f )
                {
                    sane = false;
                    break;
                }
            }

            if ( !sane || full_size.x <= 0.0f || full_size.y <= 0.0f || full_size.z <= 0.0f )
                continue;

            // Only things that can actually stop movement are occluders.
            std::uint8_t flags = 0;
            if ( !g_memory.try_read( address + Offsets::Primitive::Flags, flags ) )
                continue;

            if ( ( flags & flag_can_collide ) == 0 )
                continue;

            // Every axis must have real extent.
            //
            // The container holds flat primitives as well as boxes. One measured
            // entry had size (0.0, 0.0, 2.1): a plane with no thickness on two
            // axes, positioned at the origin. A slab test against it is
            // degenerate -- with half-size zero the parallel-axis branch compares
            // against zero, and a ray whose origin lies on the plane passes the
            // test -- so it intersected the camera-to-bone ray from 200 studs
            // away and made every entity in the game read as occluded.
            //
            // A surface with no thickness on an axis is not cover in any
            // direction that axis can block.
            constexpr float minimum_axis_extent = 0.05f;

            if ( full_size.x < minimum_axis_extent || full_size.y < minimum_axis_extent || full_size.z < minimum_axis_extent )
                continue;

            if ( full_size.x < minimum_occluder_size && full_size.y < minimum_occluder_size && full_size.z < minimum_occluder_size )
                continue;

            // Reject anything large enough to contain the camera.
            //
            // The container holds the map's terrain: measured, a slab of
            // 2044 x 252 x 2044 studs centred on the origin, with the camera at
            // y = 9.4 inside it. Every ray from the camera therefore started
            // inside that volume and the slab test reported an intersection, so
            // every entity in the game read as occluded.
            //
            // A box that encloses the viewer is not cover: nothing can be behind
            // something you are inside. The extent cap is what separates terrain
            // and skyboxes from walls.
            if ( full_size.x > maximum_occluder_size || full_size.y > maximum_occluder_size || full_size.z > maximum_occluder_size )
                continue;

            box.half_size = full_size * 0.5f;
            box.primitive = address;

            out.push_back( box );
        }

        // Deduplicate primitive addresses before publishing.
        std::sort( out.begin( ), out.end( ), []( const visibility::box_t& a, const visibility::box_t& b )
                   {
                       if ( a.primitive != b.primitive ) return a.primitive < b.primitive;
                       return false;
                   } );

        out.erase( std::unique( out.begin( ), out.end( ), []( const visibility::box_t& a, const visibility::box_t& b )
                                {
                                    return a.primitive == b.primitive;
                                } ),
                   out.end( ) );

        g_stage.store( stage_t::collected, std::memory_order_relaxed );
    }

    void refresh_loop( )
    {
        std::vector< visibility::box_t > fresh;

        while ( true )
        {
            {
                std::unique_lock lock( g_lifecycle_mutex );
                if ( g_wake.wait_for( lock, std::chrono::milliseconds( 500 ), []( ) { return !g_running.load( ); } ) )
                    break;
            }

            collect_boxes( fresh );

            {
                std::unique_lock lock( g_mutex );
                g_boxes = fresh;
                g_box_count.store( g_boxes.size( ), std::memory_order_relaxed );
            }
        }
    }
}  // namespace

namespace visibility
{
    void start( )
    {
        {
            std::unique_lock lock( g_lifecycle_mutex );
            if ( g_worker.joinable( ) )
                return;

            g_running.store( true );
        }

        g_worker = std::thread( refresh_loop );
    }

    void stop( )
    {
        {
            std::unique_lock lock( g_lifecycle_mutex );
            if ( !g_worker.joinable( ) )
                return;

            g_running.store( false );
        }

        g_wake.notify_all( );
        g_worker.join( );

        std::unique_lock lock( g_mutex );
        g_boxes.clear( );
        g_box_count.store( 0, std::memory_order_relaxed );
    }

    std::size_t box_count( )
    {
        return g_box_count.load( std::memory_order_relaxed );
    }

    bool is_visible( const vector3& from, const vector3& to, const std::vector< std::uint64_t >& ignore )
    {
        std::shared_lock lock( g_mutex );

        // No geometry means no answer. Reporting "visible" here would let the
        // aimbot shoot through walls during the first half second, which is
        // worse than reporting "not visible" and having the user wait.
        if ( g_boxes.empty( ) )
            return false;

        const vector3 raw = to - from;
        const float length = raw.length( );

        if ( length < 1e-4f )
            return true;

        const vector3 direction = raw / length;

        for ( const box_t& box : g_boxes )
        {
            // Skip the entity's own parts. Without this the camera-to-bone ray
            // strikes the torso it is aimed at and every entity reads as blocked.
            if ( !ignore.empty( ) &&
                 std::find( ignore.begin( ), ignore.end( ), box.primitive ) != ignore.end( ) )
                continue;
            // The ray is transformed into the box's local space rather than the
            // box into world space: one rotation per box, not eight corners.
            const vector3 origin = from - box.position;

            const std::array< float, 9 >& r = box.rotation;

            // The stored rotation maps local to world, so its transpose maps
            // world to local: column i of the matrix becomes row i of the
            // product below.
            const vector3 local_origin{
                origin.x * r[ 0 ] + origin.y * r[ 3 ] + origin.z * r[ 6 ],
                origin.x * r[ 1 ] + origin.y * r[ 4 ] + origin.z * r[ 7 ],
                origin.x * r[ 2 ] + origin.y * r[ 5 ] + origin.z * r[ 8 ],
            };

            const vector3 local_direction{
                direction.x * r[ 0 ] + direction.y * r[ 3 ] + direction.z * r[ 6 ],
                direction.x * r[ 1 ] + direction.y * r[ 4 ] + direction.z * r[ 7 ],
                direction.x * r[ 2 ] + direction.y * r[ 5 ] + direction.z * r[ 8 ],
            };

            // Slab test against the axis-aligned box in local space.
            float t_min = 0.0f;
            float t_max = length;
            bool intersects = true;

            const float origin_components[ 3 ] = { local_origin.x, local_origin.y, local_origin.z };
            const float direction_components[ 3 ] = { local_direction.x, local_direction.y, local_direction.z };
            const float half_components[ 3 ] = { box.half_size.x, box.half_size.y, box.half_size.z };

            for ( int axis = 0; axis < 3 && intersects; ++axis )
            {
                const float o = origin_components[ axis ];
                const float d = direction_components[ axis ];
                const float h = half_components[ axis ];

                if ( std::fabs( d ) < 1e-8f )
                {
                    // Parallel to this slab: a miss if the origin is outside it.
                    if ( o < -h || o > h )
                        intersects = false;

                    continue;
                }

                const float inverse = 1.0f / d;
                float t1 = ( -h - o ) * inverse;
                float t2 = ( h - o ) * inverse;

                if ( t1 > t2 )
                    std::swap( t1, t2 );

                if ( t1 > t_min )
                    t_min = t1;

                if ( t2 < t_max )
                    t_max = t2;

                if ( t_min > t_max )
                    intersects = false;
            }

            if ( intersects )
                return false;
        }

        return true;
    }

    const char* last_stage( )
    {
        switch ( g_stage.load( std::memory_order_relaxed ) )
        {
            case stage_t::no_memory:    return "no process handle";
            case stage_t::no_datamodel: return "no DataModel";
            case stage_t::no_workspace: return "no Workspace";
            case stage_t::no_world:     return "no World";
            case stage_t::no_slots:     return "slot array unreadable";
            case stage_t::invalid_range: return "invalid primitive range";
            case stage_t::collected:    return g_box_count.load( std::memory_order_relaxed ) ? "collected" : "collected: no eligible occluders";
            case stage_t::none:
            default:                    return "no pass completed yet";
        }
    }

    std::vector< box_t > snapshot( )
    {
        std::shared_lock lock( g_mutex );
        return g_boxes;
    }
}  // namespace visibility

