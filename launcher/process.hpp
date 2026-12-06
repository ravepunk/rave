#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace launch_support
{
    // The trailing separator makes this directly usable as a sibling-file prefix.
    [[nodiscard]] inline std::wstring module_directory( )
    {
        std::wstring path( MAX_PATH, L'\0' );
        for ( ;; )
        {
            const DWORD size = static_cast< DWORD >( path.size( ) );
            const DWORD length = GetModuleFileNameW( nullptr, path.data( ), size );
            if ( length == 0 )
                return {};
            if ( length < size )
            {
                path.resize( length );
                const auto separator = path.find_last_of( L"\\/" );
                if ( separator == std::wstring::npos )
                {
                    SetLastError( ERROR_BAD_PATHNAME );
                    return {};
                }
                path.resize( separator + 1 );
                return path;
            }
            if ( path.size( ) >= 32768 )
            {
                SetLastError( ERROR_FILENAME_EXCED_RANGE );
                return {};
            }
            path.resize( path.size( ) * 2 < 32768 ? path.size( ) * 2 : 32768 );
        }
    }

    // Microsoft CRT command-line quoting: backslashes are special only before
    // quotes, including the closing quote. Ordinary path separators stay intact.
    [[nodiscard]] inline std::wstring quote_argument( std::wstring_view argument )
    {
        std::wstring quoted( 1, L'"' );
        std::size_t slashes = 0;
        for ( const wchar_t character : argument )
        {
            if ( character == L'\\' )
            {
                ++slashes;
                continue;
            }
            quoted.append( character == L'"' ? slashes * 2 + 1 : slashes, L'\\' );
            quoted.push_back( character );
            slashes = 0;
        }
        quoted.append( slashes * 2, L'\\' );
        quoted.push_back( L'"' );
        return quoted;
    }

    class child_process
    {
    public:
        child_process( ) = default;
        child_process( const child_process& ) = delete;
        child_process& operator=( const child_process& ) = delete;

        child_process( child_process&& other ) noexcept
            : handle_( std::exchange( other.handle_, nullptr ) ),
              last_error_( other.last_error_ ), exit_code_( other.exit_code_ )
        {
        }

        child_process& operator=( child_process&& other ) noexcept
        {
            if ( this != &other )
            {
                close( );
                handle_ = std::exchange( other.handle_, nullptr );
                last_error_ = other.last_error_;
                exit_code_ = other.exit_code_;
            }
            return *this;
        }

        // Closing a launcher never terminates a program that it already started.
        ~child_process( ) { close( ); }

        [[nodiscard]] bool start( const std::wstring& executable,
                                  const std::wstring& directory,
                                  const std::vector< std::wstring >& arguments )
        {
            if ( running( ) )
            {
                last_error_ = ERROR_BUSY;
                return false;
            }
            last_error_ = ERROR_SUCCESS;
            exit_code_ = 0;
            if ( executable.empty( ) || executable.find( L'\0' ) != std::wstring::npos ||
                 directory.find( L'\0' ) != std::wstring::npos )
            {
                last_error_ = ERROR_INVALID_PARAMETER;
                return false;
            }

            std::wstring command = quote_argument( executable );
            for ( const auto& argument : arguments )
            {
                if ( argument.find( L'\0' ) != std::wstring::npos )
                {
                    last_error_ = ERROR_INVALID_PARAMETER;
                    return false;
                }
                command.push_back( L' ' );
                command += quote_argument( argument );
                if ( command.size( ) >= 32767 )
                {
                    last_error_ = ERROR_FILENAME_EXCED_RANGE;
                    return false;
                }
            }
            if ( command.size( ) >= 32767 )
            {
                last_error_ = ERROR_FILENAME_EXCED_RANGE;
                return false;
            }

            STARTUPINFOW startup{};
            startup.cb = sizeof( startup );
            PROCESS_INFORMATION process{};
            if ( !CreateProcessW( executable.c_str( ), command.data( ), nullptr, nullptr,
                                  FALSE, CREATE_NO_WINDOW, nullptr,
                                  directory.empty( ) ? nullptr : directory.c_str( ),
                                  &startup, &process ) )
            {
                last_error_ = GetLastError( );
                return false;
            }
            handle_ = process.hProcess;
            CloseHandle( process.hThread );
            exit_code_ = STILL_ACTIVE;
            return true;
        }

        // Nonblocking. True exactly once per completed launch, so the UI can
        // publish completion without repeating the same notification each frame.
        [[nodiscard]] bool poll( )
        {
            if ( !handle_ )
                return false;
            const DWORD wait = WaitForSingleObject( handle_, 0 );
            if ( wait == WAIT_TIMEOUT )
                return false;
            if ( wait == WAIT_OBJECT_0 )
            {
                if ( !GetExitCodeProcess( handle_, &exit_code_ ) )
                    last_error_ = GetLastError( );
                else
                    last_error_ = ERROR_SUCCESS;
            }
            else
                last_error_ = GetLastError( );
            close( );
            return true;
        }

        // The handle is owned until poll observes completion. Call poll once
        // per UI frame before deciding whether another launch is allowed.
        [[nodiscard]] bool running( ) const noexcept { return handle_ != nullptr; }
        [[nodiscard]] DWORD last_error( ) const noexcept { return last_error_; }
        [[nodiscard]] DWORD exit_code( ) const noexcept { return exit_code_; }

    private:
        void close( ) noexcept
        {
            if ( handle_ )
                CloseHandle( handle_ );
            handle_ = nullptr;
        }

        HANDLE handle_ = nullptr;
        DWORD last_error_ = ERROR_SUCCESS;
        DWORD exit_code_ = 0;
    };
}
