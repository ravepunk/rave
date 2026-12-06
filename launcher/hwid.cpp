#include "hwid.hpp"

#include <windows.h>

namespace
{
    // The registry value is at most 64 bytes, but a malformed one could be
    // longer. The buffer is fixed rather than dynamically sized so a hostile or
    // corrupt value cannot drive an allocation.
    constexpr DWORD buffer_bytes = 512;
}

namespace hwid
{
    bool looks_like_guid( std::string_view value )
    {
        // Two shapes occur in the field, and both are accepted.
        //
        // The canonical form Windows displays is 36 characters with hyphens:
        // 8-4-4-4-12. But the value actually stored under MachineGuid is written
        // without separators on a normal install: this machine holds
        // "0f1e2d3c4b5a69788796a5b4c3d2e1f0", 32 characters of bare hex.
        //
        // An earlier revision required the hyphenated form and would have refused
        // every machine that stores the compact shape -- which the probe caught
        // here before it reached a server. The length check is what makes the two
        // unambiguous; accepting a hyphenated string of any other length would
        // let a malformed read through.
        const bool hyphenated = value.size( ) == 36;
        const bool compact = value.size( ) == 32;

        if ( !hyphenated && !compact )
            return false;

        for ( std::size_t i = 0; i < value.size( ); ++i )
        {
            if ( hyphenated && ( i == 8 || i == 13 || i == 18 || i == 23 ) )
            {
                if ( value[ i ] != '-' )
                    return false;

                continue;
            }

            const char c = value[ i ];
            const bool hex = ( c >= '0' && c <= '9' ) || ( c >= 'a' && c <= 'f' ) || ( c >= 'A' && c <= 'F' );

            if ( !hex )
                return false;
        }

        return true;
    }

    std::string machine_guid( )
    {
        HKEY key = nullptr;

        // Read-only and no elevation required: this key is world-readable.
        if ( RegOpenKeyExW( HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Cryptography", 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &key ) !=
             ERROR_SUCCESS )
        {
            return {};
        }

        // RAII by hand rather than a helper type: this is the only registry read
        // in the project and a two-line guard at each exit keeps the intent
        // visible.
        wchar_t wide[ buffer_bytes / sizeof( wchar_t ) ]{};
        DWORD type = 0;
        DWORD bytes = sizeof( wide ) - sizeof( wchar_t );

        const LONG status = RegQueryValueExW( key, L"MachineGuid", nullptr, &type, reinterpret_cast< LPBYTE >( wide ), &bytes );
        RegCloseKey( key );

        if ( status != ERROR_SUCCESS || ( type != REG_SZ && type != REG_EXPAND_SZ ) )
            return {};

        // The stored value includes a terminating null, so the usable length is
        // one character shorter than the byte count.
        if ( bytes < sizeof( wchar_t ) )
            return {};

        const std::size_t characters = bytes / sizeof( wchar_t );

        // Trim a trailing null if the value was not null-terminated within the
        // reported size.
        std::size_t length = characters;
        while ( length > 0 && wide[ length - 1 ] == L'\0' )
            --length;

        if ( length == 0 )
            return {};

        // Narrowed with an explicit conversion so the encoding is a decision
        // rather than an accident. A GUID is ASCII, so the active code page
        // cannot alter it.
        const int needed = WideCharToMultiByte(
            CP_ACP, 0, wide, static_cast< int >( length ), nullptr, 0, nullptr, nullptr );

        if ( needed <= 0 )
            return {};

        std::string narrow( static_cast< std::size_t >( needed ), '\0' );

        if ( WideCharToMultiByte( CP_ACP, 0, wide, static_cast< int >( length ), narrow.data( ), needed, nullptr, nullptr ) != needed )
            return {};

        return narrow;
    }
}
