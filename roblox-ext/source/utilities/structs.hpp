#ifndef structs_hpp
#define structs_hpp

#include <cstddef>
#include <cstdint>

#include <framework/math.hpp>
#include <framework/offsets.hpp>

struct vector_t
{
    std::uint64_t first = 0;
    std::uint64_t last = 0;
    std::uint64_t end = 0;

    [[nodiscard]] bool empty( ) const noexcept
    {
        return first == 0 || last == 0 || last <= first;
    }

    [[nodiscard]] std::size_t byte_size( ) const noexcept
    {
        return empty( ) ? 0 : static_cast< std::size_t >( last - first );
    }
};

static_assert( sizeof( vector_t ) == 24, "Roblox Array header is three pointers" );

struct shared_pointer_t
{
    std::uint64_t object = 0;
    std::uint64_t ref = 0;
};

static_assert( sizeof( shared_pointer_t ) == 16, "Roblox shared_ptr is two pointers" );

struct sso_string_t
{
    union
    {
        char buffer[ 16 ];
        std::uint64_t ptr = 0;
    } string;

    std::size_t length = 0;
    std::size_t capacity = 0;
};

static_assert( sizeof( sso_string_t ) == 32, "Roblox std::string is 32 bytes on x64" );

// The primitive is read from Offsets::Primitive::Rotation, so the struct starts
// at the rotation matrix and must cover through Size. The padding arrays are
// derived from the offsets table, which keeps the layout in lockstep with a
// refreshed dump instead of hardcoding a second copy of the numbers.
struct primitive_t
{
    matrix3 rotation;
    vector3 position;
    vector3 linear_velocity;
    vector3 angular_velocity;
    std::uint8_t pad_1[ Offsets::Primitive::Flags - ( Offsets::Primitive::AssemblyAngularVelocity + sizeof( vector3 ) ) ];
    std::uint8_t flags = 0;
    std::uint8_t pad_2[ Offsets::Primitive::Size - ( Offsets::Primitive::Flags + 1 ) ];
    vector3 size;
};

static_assert( offsetof( primitive_t, rotation ) == 0, "primitive starts at the rotation" );
static_assert(
    offsetof( primitive_t, position ) == Offsets::Primitive::Position - Offsets::Primitive::Rotation,
    "position offset must match the dump" );
static_assert(
    offsetof( primitive_t, linear_velocity ) == Offsets::Primitive::AssemblyLinearVelocity - Offsets::Primitive::Rotation,
    "linear velocity offset must match the dump" );
static_assert(
    offsetof( primitive_t, angular_velocity ) == Offsets::Primitive::AssemblyAngularVelocity - Offsets::Primitive::Rotation,
    "angular velocity offset must match the dump" );
static_assert( offsetof( primitive_t, flags ) == Offsets::Primitive::Flags - Offsets::Primitive::Rotation, "flags offset must match the dump" );
static_assert( offsetof( primitive_t, size ) == Offsets::Primitive::Size - Offsets::Primitive::Rotation, "size offset must match the dump" );

#endif  // structs_hpp
