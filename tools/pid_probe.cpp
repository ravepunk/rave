// Isolates get_pid_by_name from the rest of the attach path.
//
// The overlay reported "attach: waiting" with a live Roblox process whose name
// matched the expected string exactly, so the failure is somewhere between the
// Toolhelp walk and the byte comparison. This reproduces that walk on its own,
// printing each step, so the cause is visible instead of inferred.

#include <cstdio>
#include <cstring>
#include <string_view>
#include <windows.h>
#include <tlhelp32.h>

namespace
{
    std::int32_t lookup( std::string_view process_name, bool verbose )
    {
        HANDLE snapshot = CreateToolhelp32Snapshot( TH32CS_SNAPPROCESS, 0 );
        if ( snapshot == INVALID_HANDLE_VALUE )
        {
            std::printf( "snapshot failed, gle=%lu\n", GetLastError( ) );
            return 0;
        }

        PROCESSENTRY32 entry{};
        entry.dwSize = sizeof( entry );

        std::printf( "sizeof(PROCESSENTRY32) = %zu\n", sizeof( entry ) );
        std::printf( "wanted                 = [%.*s] len=%zu\n",
                     static_cast< int >( process_name.size( ) ), process_name.data( ), process_name.size( ) );

        if ( !Process32First( snapshot, &entry ) )
        {
            std::printf( "Process32First failed, gle=%lu\n", GetLastError( ) );
            CloseHandle( snapshot );
            return 0;
        }

        int scanned = 0;
        std::int32_t found = 0;

        do
        {
            ++scanned;

            const std::size_t entry_length = std::strlen( entry.szExeFile );

            if ( verbose && entry_length > 0 && entry.szExeFile[ 0 ] == 'R' )
            {
                std::printf( "  candidate pid=%lu name=[%s] len=%zu\n",
                             entry.th32ProcessID, entry.szExeFile, entry_length );
            }

            if ( entry_length != process_name.size( ) )
                continue;

            if ( _strnicmp( entry.szExeFile, process_name.data( ), entry_length ) == 0 )
            {
                found = static_cast< std::int32_t >( entry.th32ProcessID );
                std::printf( "  MATCH pid=%lu name=[%s]\n", entry.th32ProcessID, entry.szExeFile );
                break;
            }
        } while ( Process32Next( snapshot, &entry ) );

        std::printf( "scanned=%d found=%d\n", scanned, found );
        CloseHandle( snapshot );
        return found;
    }
}  // namespace

int main( )
{
    std::printf( "--- exact literal from datamodel.cpp ---\n" );
    const std::int32_t a = lookup( "RobloxPlayerBeta.exe", true );

    std::printf( "\n--- via strlen of the same literal ---\n" );
    const char* literal = "RobloxPlayerBeta.exe";
    std::printf( "strlen(literal) = %zu\n", std::strlen( literal ) );
    const std::int32_t b = lookup( std::string_view( literal ), false );

    std::printf( "\nresult a=%d b=%d\n", a, b );
    return 0;
}
