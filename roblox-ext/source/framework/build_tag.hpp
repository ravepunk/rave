#ifndef build_tag_hpp
#define build_tag_hpp

#include <cstdio>

// Build identity.
//
// Every binary carries a tag identifying who it was built for. It appears in
// --report, in the diagnostics panel, and in the window title, so a copy that
// turns up somewhere can be traced to the build it came from without needing to
// inspect the file.
//
// This is attribution, not protection. A string in a binary can be removed by
// anyone who cares to, and nothing here tries to stop that. What it does is make
// the origin of a leaked copy unambiguous, which is the part that is actually
// achievable.

namespace build_tag
{
    // Product name. Used for the window class, the window title and the install
    // directory, so a build is identifiable at a glance rather than by its file
    // name alone.
    constexpr const char* product = "rave";

    // Distribution channel. "alpha" for a build handed to a tester.
    constexpr const char* channel = "alpha";

    // Who this build was made for. Changing this string and rebuilding produces
    // a binary attributable to a different recipient.
    constexpr const char* recipient = "friend-01";

    // Bumped by hand when a build is handed out. Lets two copies for the same
    // recipient be told apart.
    constexpr int revision = 1;

    // Compiled in, so the date matches the binary rather than the source.
    constexpr const char* compiled = __DATE__ " " __TIME__;

    // Full tag, rendered on demand. Not constexpr because it needs a buffer; the
    // function is called from the report and the panel, both of which run at most
    // once a frame.
    [[nodiscard]] inline const char* line( ) noexcept
    {
        static char buffer[ 192 ];

        std::snprintf( buffer,
                       sizeof( buffer ),
                       "%s %s rev%d  for %s  built %s",
                       product,
                       channel,
                       revision,
                       recipient,
                       compiled );

        return buffer;
    }
}  // namespace build_tag

#endif  // build_tag_hpp

