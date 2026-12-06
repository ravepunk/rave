#ifndef offsets_verify_hpp
#define offsets_verify_hpp

#include <cstdint>
#include <string>
#include <string_view>

// Reads the running client's version string from its install folder and compares
// it against Offsets::ClientVersion. A mismatch is not fatal on its own, but it
// means every offset past the first struct change is stale, and stale offsets
// fail silently: reads return STATUS_ACCESS_VIOLATION and the cache stays empty.
//
// version_from_process  - path of the running RobloxPlayerBeta.exe, taken from
//                         the module snapshot, e.g.
//                         C:\Users\x\AppData\Local\Roblox\Versions\version-5cf2...\RobloxPlayerBeta.exe
// version_from_folder   - derives the version from that path's parent folder name
namespace offsets_verify
{
    struct result_t
    {
        bool ok = false;
        bool found = false;
        std::string running;
        std::string expected;
    };

    // Extracts "version-xxxxxxxxxxxxxxxx" from a full path. Empty on failure.
    [[nodiscard]] std::string version_from_path( std::string_view path );

    // Fills Offsets::running_version / Offsets::verified. Call once after the
    // target process is located and before the entity cache starts reading.
    [[nodiscard]] result_t check( std::string_view process_path );

    // Human readable one-liner for the overlay menu.
    [[nodiscard]] std::string describe( const result_t& result );
}  // namespace offsets_verify

#endif  // offsets_verify_hpp
