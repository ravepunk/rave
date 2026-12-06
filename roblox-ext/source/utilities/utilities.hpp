#ifndef utilities_hpp
#define utilities_hpp

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include <framework/memory/memory.hpp>
#include <framework/offsets.hpp>
#include <utilities/structs.hpp>

inline memory_t g_memory;

// Heap-string read failures, with the descriptor that produced them. Kept in a
// small ring so a nonzero count can be explained without re-running under a
// debugger: the last few (length, capacity, pointer) triples are retained.
struct heap_string_failure_t
{
    std::uint64_t length = 0;
    std::uint64_t capacity = 0;
    std::uint64_t pointer = 0;
    std::uint64_t address = 0;
};

inline std::array< heap_string_failure_t, 8 > g_heap_string_failures{};
inline std::size_t g_heap_string_failure_count = 0;
inline std::size_t g_heap_string_failure_next = 0;

inline void note_heap_string_failure( std::uint64_t address, const sso_string_t& sso ) noexcept
{
    const std::size_t slot = g_heap_string_failure_next % g_heap_string_failures.size( );

    g_heap_string_failures[ slot ].length = sso.length;
    g_heap_string_failures[ slot ].capacity = sso.capacity;
    g_heap_string_failures[ slot ].pointer = sso.string.ptr;
    g_heap_string_failures[ slot ].address = address;

    ++g_heap_string_failure_next;
    ++g_heap_string_failure_count;
}

struct object_base_t
{
    std::uint64_t address = 0;

    constexpr object_base_t( ) noexcept = default;
    constexpr explicit object_base_t( std::uint64_t addr ) noexcept : address( addr )
    {
    }

    [[nodiscard]] bool valid( ) const noexcept
    {
        return address != 0;
    }

    [[nodiscard]] bool operator==( const object_base_t& other ) const noexcept
    {
        return address == other.address;
    }

    [[nodiscard]] bool operator!=( const object_base_t& other ) const noexcept
    {
        return !( *this == other );
    }

    template< typename T >
    [[nodiscard]] T get_member( std::uint64_t offset ) const noexcept
    {
        return g_memory.read< T >( address + offset );
    }

    template< typename T >
    [[nodiscard]] bool try_member( std::uint64_t offset, T& out ) const noexcept
    {
        return g_memory.try_read( address + offset, out );
    }
};

// Reads a Roblox std::string laid out as SSO. Invariants checked, in order:
//   - the descriptor itself must be readable
//   - length must be within [1, max_length]
//   - capacity must be >= length, otherwise the header is garbage
//   - for the heap case the data pointer must be readable and in a sane range
// A single failed check returns the fallback rather than a half-decoded string.
inline std::string read_string( std::uint64_t address, const char* fallback = "unknown" )
{
    constexpr std::size_t max_length = 256;
    constexpr std::size_t sso_capacity = 16;

    sso_string_t sso{};
    if ( !g_memory.try_read( address, sso ) )
        return fallback;

    if ( sso.length == 0 || sso.length > max_length )
        return fallback;

    if ( sso.capacity < sso.length )
        return fallback;

    if ( sso.length < sso_capacity )
    {
        std::string result( sso.string.buffer, sso.length );
        return result.empty( ) ? fallback : result;
    }

    // Heap case. A pointer below 0x10000 is never a valid user-mode address on
    // Windows, so it means the descriptor was misread.
    if ( sso.string.ptr < 0x10000 )
        return fallback;

    std::string result( sso.length, '\0' );
    if ( !g_memory.read_buffer( sso.string.ptr, result.data( ), result.size( ) ) )
    {
        // A heap payload that disappears between the descriptor read above and
        // this transfer means the client freed the string mid-read. Recorded so
        // the count can be attributed instead of guessed at.
        note_heap_string_failure( address, sso );
        return fallback;
    }

    return result.empty( ) ? fallback : result;
}

// Walks a Roblox Array of shared_ptr<Instance>. Gaps are skipped rather than
// treated as the end: the container is mutated by the client while we read it,
// so a zero slot means "not populated yet", not "list over". A fully zero page
// past the midpoint is the signal that the tail is uninitialised.
inline std::vector< std::uint64_t > read_shared_addresses( std::uint64_t container, std::size_t max_count = 4000 )
{
    std::vector< std::uint64_t > result;
    if ( !container )
        return result;

    vector_t vec{};
    if ( !g_memory.try_read( container, vec ) )
        return result;

    if ( vec.empty( ) )
        return result;

    const std::size_t count = vec.byte_size( ) / sizeof( shared_pointer_t );
    if ( count == 0 )
        return result;

    if ( count > max_count )
        return result;

    std::vector< shared_pointer_t > buffer( count );

    // A partial read is usable: the slots that arrived are valid, and the tail
    // that did not is treated as unpopulated below. Demanding the whole array in
    // one transfer discarded every child of a container whose last page was not
    // committed.
    std::size_t received = 0;
    if ( !g_memory.read_partial( vec.first, buffer.data( ), buffer.size( ) * sizeof( shared_pointer_t ), received ) )
        return result;

    const std::size_t usable = received / sizeof( shared_pointer_t );
    if ( usable == 0 )
        return result;

    result.reserve( usable );

    std::size_t holes = 0;
    for ( std::size_t i = 0; i < usable; ++i )
    {
        const auto& slot = buffer[ i ];

        if ( slot.object )
        {
            result.push_back( slot.object );
            holes = 0;
            continue;
        }

        // Tolerate isolated holes, but stop once a long run of empty slots
        // indicates we reached the uninitialised tail of the allocation.
        if ( ++holes >= 32 )
            break;
    }

    return result;
}

#endif  // utilities_hpp
