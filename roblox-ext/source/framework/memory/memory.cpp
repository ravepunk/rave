#include <framework/memory/memory.hpp>

#include <cstring>
#include <cwchar>
#include <memory>

namespace
{
    struct handle_guard
    {
        HANDLE handle = nullptr;

        explicit handle_guard( HANDLE h ) noexcept : handle( h )
        {
        }

        ~handle_guard( )
        {
            if ( handle && handle != INVALID_HANDLE_VALUE )
                CloseHandle( handle );
        }

        handle_guard( const handle_guard& ) = delete;
        handle_guard& operator=( const handle_guard& ) = delete;
    };
}  // namespace

std::int32_t get_pid_by_name( std::string_view process_name ) noexcept
{
    handle_guard snapshot( CreateToolhelp32Snapshot( TH32CS_SNAPPROCESS, 0 ) );
    if ( !snapshot.handle || snapshot.handle == INVALID_HANDLE_VALUE )
        return 0;

    // Keep the structure, API and executable-name comparison explicitly wide.
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof( entry );

    if ( !Process32FirstW( snapshot.handle, &entry ) )
        return 0;

    // The wanted name as wide text, built once. The caller passes a narrow view,
    // interpreted using the Windows ANSI code page.
    wchar_t wanted[ MAX_PATH ]{};
    const int wanted_length = MultiByteToWideChar(
        CP_ACP, 0, process_name.data( ), static_cast< int >( process_name.size( ) ), wanted, MAX_PATH - 1 );

    if ( wanted_length <= 0 )
        return 0;

    do
    {
        if ( entry.szExeFile[ 0 ] == L'\0' )
            continue;

        // Length first, then a bounded case-insensitive compare. Comparing whole
        // buffers is safe here because both sides are null-terminated, but the
        // length check keeps the cost down over a few hundred entries.
        const std::size_t entry_length = std::wcslen( entry.szExeFile );
        if ( entry_length != static_cast< std::size_t >( wanted_length ) )
            continue;

        if ( _wcsnicmp( entry.szExeFile, wanted, entry_length ) == 0 )
            return static_cast< std::int32_t >( entry.th32ProcessID );
    } while ( Process32NextW( snapshot.handle, &entry ) );

    return 0;
}

std::uint64_t get_image_base_from_pid( std::int32_t pid ) noexcept
{
    if ( pid <= 0 )
        return 0;

    handle_guard snapshot( CreateToolhelp32Snapshot( TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, static_cast< DWORD >( pid ) ) );
    if ( !snapshot.handle || snapshot.handle == INVALID_HANDLE_VALUE )
        return 0;

    MODULEENTRY32W entry{};
    entry.dwSize = sizeof( entry );

    if ( !Module32FirstW( snapshot.handle, &entry ) )
        return 0;

    return reinterpret_cast< std::uint64_t >( entry.modBaseAddr );
}

std::uint64_t get_module_base_from_pid( std::int32_t pid, std::string_view module_name ) noexcept
{
    if ( pid <= 0 )
        return 0;

    handle_guard snapshot( CreateToolhelp32Snapshot( TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, static_cast< DWORD >( pid ) ) );
    if ( !snapshot.handle || snapshot.handle == INVALID_HANDLE_VALUE )
        return 0;

    MODULEENTRY32W entry{};
    entry.dwSize = sizeof( entry );

    if ( !Module32FirstW( snapshot.handle, &entry ) )
        return 0;

    wchar_t wanted[ MAX_PATH ]{};
    const int wanted_length = MultiByteToWideChar(
        CP_ACP, 0, module_name.data( ), static_cast< int >( module_name.size( ) ), wanted, MAX_PATH - 1 );

    if ( wanted_length <= 0 )
        return 0;

    do
    {
        if ( _wcsicmp( entry.szModule, wanted ) == 0 )
            return reinterpret_cast< std::uint64_t >( entry.modBaseAddr );
    } while ( Module32NextW( snapshot.handle, &entry ) );

    return 0;
}

std::string get_module_path_from_pid( std::int32_t pid, std::string_view module_name ) noexcept
{
    if ( pid <= 0 )
        return {};

    handle_guard snapshot( CreateToolhelp32Snapshot( TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, static_cast< DWORD >( pid ) ) );
    if ( !snapshot.handle || snapshot.handle == INVALID_HANDLE_VALUE )
        return {};

    MODULEENTRY32W entry{};
    entry.dwSize = sizeof( entry );

    if ( !Module32FirstW( snapshot.handle, &entry ) )
        return {};

    // The caller's name is narrow; the module list is wide. An empty name means
    // "the first entry", which is the executable image itself.
    wchar_t wanted[ MAX_PATH ]{};
    const bool match_by_name = !module_name.empty( );

    if ( match_by_name )
    {
        const int wanted_length = MultiByteToWideChar(
            CP_ACP, 0, module_name.data( ), static_cast< int >( module_name.size( ) ), wanted, MAX_PATH - 1 );

        if ( wanted_length <= 0 )
            return {};
    }

    do
    {
        if ( !match_by_name || _wcsicmp( entry.szModule, wanted ) == 0 )
        {
            // Converted back rather than returned as wide: the caller parses the
            // version out of this path, and the parser works on narrow text. A
            // path outside the ANSI code page would lose characters here, which
            // is not the case for a Roblox install under %LOCALAPPDATA%.
            char narrow[ MAX_PATH * 2 ]{};
            const int converted = WideCharToMultiByte(
                CP_ACP, 0, entry.szExePath, -1, narrow, static_cast< int >( sizeof( narrow ) ) - 1, nullptr, nullptr );

            if ( converted <= 0 )
                return {};

            return std::string( narrow );
        }
    } while ( Module32NextW( snapshot.handle, &entry ) );

    return {};
}

bool memory_t::read_buffer( std::uint64_t address, void* buffer, std::size_t size ) const noexcept
{
    std::size_t read = 0;
    if ( !read_partial( address, buffer, size, read ) )
        return false;

    return read == size;
}

bool memory_t::read_partial( std::uint64_t address, void* buffer, std::size_t size, std::size_t& read_out ) const noexcept
{
    read_out = 0;

    if ( !valid( ) || !buffer || size == 0 || address == 0 )
        return false;

    SIZE_T bytes_read = 0;
    const long status = nt_read_virtual_mem( handle, reinterpret_cast< PVOID >( address ), buffer, size, &bytes_read );

    read_out = static_cast< std::size_t >( bytes_read );

    // A partial transfer still copied data into the buffer and is reported
    // through read_out, so it is not a failure. Only a status that moved nothing
    // counts as one. Requiring the full size here is what discarded entire child
    // lists whenever the tail of the array sat in a page the target had not
    // committed.
    if ( status != 0 && bytes_read == 0 )
    {
        ++failures;
        ++failures_buffered;
        return false;
    }

    if ( status != 0 )
        ++partial_reads;

    return true;
}

bool memory_t::write_buffer( std::uint64_t address, const void* buffer, std::size_t size ) noexcept
{
    if ( !valid( ) || !buffer || size == 0 )
        return false;

    SIZE_T bytes_written = 0;
    const long status =
        nt_write_virtual_mem( handle, reinterpret_cast< PVOID >( address ), const_cast< PVOID >( buffer ), size, &bytes_written );

    if ( status != 0 || bytes_written != size )
    {
        ++failures;
        ++failures_buffered;
        return false;
    }

    return true;
}

