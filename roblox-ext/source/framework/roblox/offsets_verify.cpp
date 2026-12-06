#include "offsets_verify.hpp"

#include <algorithm>
#include <cctype>

#include <framework/offsets.hpp>

namespace
{
    constexpr std::string_view version_prefix = "version-";
    constexpr std::size_t version_digits = 16;

    [[nodiscard]] bool is_hex( char c ) noexcept
    {
        return ( c >= '0' && c <= '9' ) || ( c >= 'a' && c <= 'f' ) || ( c >= 'A' && c <= 'F' );
    }
}  // namespace

namespace offsets_verify
{
    std::string version_from_path( std::string_view path )
    {
        // Walk every occurrence so a path containing the word "version-" earlier
        // (for example a user profile named that way) does not win over the real
        // folder. The last valid occurrence is the one in the parent directory.
        std::string best;

        std::size_t search_from = 0;
        while ( search_from < path.size( ) )
        {
            const std::size_t at = path.find( version_prefix, search_from );
            if ( at == std::string_view::npos )
                break;

            const std::size_t digits_at = at + version_prefix.size( );
            if ( digits_at + version_digits <= path.size( ) )
            {
                const std::string_view digits = path.substr( digits_at, version_digits );
                const bool all_hex = std::all_of( digits.begin( ), digits.end( ), is_hex );

                // Must be followed by a separator or the end, otherwise this is a
                // longer identifier that merely starts with "version-".
                const std::size_t after = digits_at + version_digits;
                const bool terminated = after >= path.size( ) || path[ after ] == '\\' || path[ after ] == '/';

                if ( all_hex && terminated )
                    best.assign( path.substr( at, version_prefix.size( ) + version_digits ) );
            }

            search_from = at + 1;
        }

        return best;
    }

    result_t check( std::string_view process_path )
    {
        result_t result{};
        result.expected = Offsets::ClientVersion;
        result.running = version_from_path( process_path );
        result.found = !result.running.empty( );
        result.ok = result.found && result.running == result.expected;

        Offsets::running_version = result.running;
        Offsets::verified = result.ok;

        return result;
    }

    std::string describe( const result_t& result )
    {
        if ( !result.found )
            return "version: unknown (could not parse the client path)";

        if ( result.ok )
            return "version: " + result.running + " (matches offsets)";

        return "version mismatch: client " + result.running + " / offsets " + result.expected;
    }
}  // namespace offsets_verify
