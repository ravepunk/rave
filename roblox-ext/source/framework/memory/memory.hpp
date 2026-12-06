#ifndef memory_hpp
#define memory_hpp

#include <Windows.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include <TlHelp32.h>

#include <framework/memory/native_api.hpp>

[[nodiscard]] std::int32_t get_pid_by_name( std::string_view process_name ) noexcept;
[[nodiscard]] std::uint64_t get_image_base_from_pid( std::int32_t pid ) noexcept;
[[nodiscard]] std::uint64_t get_module_base_from_pid( std::int32_t pid, std::string_view module_name ) noexcept;
[[nodiscard]] std::string get_module_path_from_pid( std::int32_t pid, std::string_view module_name ) noexcept;

struct memory_t
{
    HANDLE handle = nullptr;
    std::uint64_t base = 0;
    std::int32_t pid = 0;

    memory_t( ) noexcept = default;

    explicit memory_t( std::int32_t pid ) noexcept : pid( pid )
    {
        handle = OpenProcess( PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION | PROCESS_QUERY_INFORMATION, FALSE, static_cast< DWORD >( pid ) );
        base = get_image_base_from_pid( pid );
    }

    memory_t( const memory_t& ) = delete;
    memory_t& operator=( const memory_t& ) = delete;

    memory_t( memory_t&& other ) noexcept : handle( other.handle ), base( other.base ), pid( other.pid )
    {
        other.handle = nullptr;
        other.base = 0;
        other.pid = 0;
    }

    memory_t& operator=( memory_t&& other ) noexcept
    {
        if ( this != &other )
        {
            close( );
            handle = other.handle;
            base = other.base;
            pid = other.pid;
            other.handle = nullptr;
            other.base = 0;
            other.pid = 0;
        }
        return *this;
    }

    ~memory_t( )
    {
        close( );
    }

    void close( ) noexcept
    {
        if ( handle && handle != INVALID_HANDLE_VALUE )
        {
            CloseHandle( handle );
        }
        handle = nullptr;
        base = 0;
        pid = 0;
    }

    [[nodiscard]] bool valid( ) const noexcept
    {
        return handle && handle != INVALID_HANDLE_VALUE && base != 0;
    }

    // Reads sizeof(T) bytes and reports whether the whole transfer succeeded.
    // Use this when the caller must distinguish "not mapped" from a legitimate
    // zero value. read<T>() below cannot make that distinction.
    template< typename T >
    [[nodiscard]] bool try_read( std::uint64_t address, T& out ) const noexcept
    {
        out = T{};
        if ( !valid( ) || address == 0 )
            return false;

        SIZE_T bytes_read = 0;
        const long status = nt_read_virtual_mem( handle, reinterpret_cast< PVOID >( address ), &out, sizeof( T ), &bytes_read );

        if ( status != 0 || bytes_read != sizeof( T ) )
        {
            ++failures;
            ++failures_typed;
            return false;
        }

        return true;
    }

    template< typename T >
    [[nodiscard]] bool try_write( std::uint64_t address, const T& value ) noexcept
    {
        if ( !valid( ) || address == 0 )
            return false;

        SIZE_T bytes_written = 0;
        const long status = nt_write_virtual_mem(
            handle,
            reinterpret_cast< PVOID >( address ),
            const_cast< PVOID >( reinterpret_cast< const void* >( &value ) ),
            sizeof( T ),
            &bytes_written );
        return status == 0 && bytes_written == sizeof( T );
    }

    // Convenience wrappers that keep the original call sites compiling. They
    // return T{} on failure, which is indistinguishable from a zero value at the
    // address; reach for try_read() whenever that matters.
    template< typename T >
    [[nodiscard]] T read( std::uint64_t address ) const noexcept
    {
        T value{};
        (void)try_read( address, value );
        return value;
    }

    template< typename T >
    bool write( std::uint64_t address, const T& value ) noexcept
    {
        return try_write( address, value );
    }

    [[nodiscard]] bool read_buffer( std::uint64_t address, void* buffer, std::size_t size ) const noexcept;
    bool write_buffer( std::uint64_t address, const void* buffer, std::size_t size ) noexcept;

    // Reads up to `size` bytes and reports how many actually arrived. A partial
    // read is not an error: the tail of a container can sit in a page the target
    // did not commit, and NtReadVirtualMemory reports the bytes it managed to
    // copy before faulting. Treating that as a hard failure discards a whole
    // child list because its last slot was unreadable.
    [[nodiscard]] bool read_partial( std::uint64_t address, void* buffer, std::size_t size, std::size_t& read_out ) const noexcept;

    // Number of reads that failed with a real NTSTATUS and transferred nothing.
    // Surfaced in the overlay so silent failure turns into a visible counter.
    [[nodiscard]] std::uint64_t failed_reads( ) const noexcept
    {
        return failures;
    }

    // Reads that transferred fewer bytes than requested but still returned data.
    // A healthy session shows these; they are not errors.
    [[nodiscard]] std::uint64_t partial_read_count( ) const noexcept
    {
        return partial_reads;
    }

    // Failures split by call site, so a counter that will not go to zero can be
    // attributed instead of guessed at. buffered counts read_buffer/read_partial
    // (string payloads and container arrays); handler counts try_read against the
    // target handle, which is the path that drives attach and entity walk.
    [[nodiscard]] std::uint64_t failed_buffered_reads( ) const noexcept
    {
        return failures_buffered;
    }

    [[nodiscard]] std::uint64_t failed_typed_reads( ) const noexcept
    {
        return failures_typed;
    }

    void reset_failures( ) const noexcept
    {
        failures = 0;
        partial_reads = 0;
        failures_buffered = 0;
        failures_typed = 0;
    }

    mutable std::uint64_t failures = 0;
    mutable std::uint64_t partial_reads = 0;
    mutable std::uint64_t failures_buffered = 0;
    mutable std::uint64_t failures_typed = 0;
};

#endif  // memory_hpp
