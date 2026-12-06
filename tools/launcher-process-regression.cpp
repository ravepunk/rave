// Exercises the launcher's process boundary using only this harmless fixture.
#include "../launcher/process.hpp"
#include <shellapi.h>
#include <cassert>
#include <cstdio>

namespace
{
    const std::wstring child_argument = L"C:\\pasta com espaços\\teste\"citação\\";

    void finish( launch_support::child_process& process )
    {
        const auto deadline = GetTickCount64( ) + 5000;
        while ( !process.poll( ) )
        {
            assert( GetTickCount64( ) < deadline );
            Sleep( 5 );
        }
        assert( !process.running( ) );
        assert( !process.poll( ) );
        assert( process.last_error( ) == ERROR_SUCCESS );
        assert( process.exit_code( ) == 61 );
    }
}

int wmain( int argc, wchar_t** argv )
{
    if ( argc == 3 && std::wstring_view( argv[ 1 ] ) == L"--survive" )
    {
        Sleep( 100 );
        const HANDLE event = OpenEventW( EVENT_MODIFY_STATE, FALSE, argv[ 2 ] );
        if ( !event )
            return 63;
        const bool signaled = SetEvent( event ) != FALSE;
        CloseHandle( event );
        return signaled ? 0 : 64;
    }
    if ( argc > 1 && std::wstring_view( argv[ 1 ] ) == L"--child" )
    {
        if ( argc != 3 || argv[ 2 ] != child_argument )
            return 62;
        Sleep( 100 );
        return 61;
    }

    const std::vector< std::wstring > cases{
        L"", L"simple", L"two words", L"with\ttab", L"\\", L"\\\\",
        L"C:\\path\\normal", L"C:\\trailing slash\\", L"C:\\with spaces\\",
        L"embedded\"quote", L"\\\"", L"\\\\\"", L"quote\"then\\\\end\\",
        L"áéíóú ç 日本語", child_argument
    };
    std::wstring line = L"\"fixture.exe\"";
    for ( const auto& argument : cases )
        line += L" " + launch_support::quote_argument( argument );
    int count = 0;
    wchar_t** parsed = CommandLineToArgvW( line.c_str( ), &count );
    assert( parsed && count == static_cast< int >( cases.size( ) + 1 ) );
    for ( std::size_t i = 0; i < cases.size( ); ++i )
        assert( cases[ i ] == parsed[ i + 1 ] );
    LocalFree( parsed );

    const std::wstring directory = launch_support::module_directory( );
    assert( !directory.empty( ) && directory.back( ) == L'\\' );
    const std::wstring self = directory + L"launcher-process-regression.exe";
    const std::vector< std::wstring > arguments{ L"--child", child_argument };
    launch_support::child_process process;
    assert( !process.running( ) && !process.poll( ) );
    assert( !process.start( directory + L"missing-launcher-fixture.exe", directory, {} ) );
    assert( process.last_error( ) == ERROR_FILE_NOT_FOUND && !process.running( ) );
    assert( !process.start( L"", directory, {} ) );
    assert( process.last_error( ) == ERROR_INVALID_PARAMETER );
    assert( !process.start( self, directory, { std::wstring( 32768, L'x' ) } ) );
    assert( process.last_error( ) == ERROR_FILENAME_EXCED_RANGE );
    assert( !process.start( self, directory, { std::wstring( L"a\0b", 3 ) } ) );
    assert( process.last_error( ) == ERROR_INVALID_PARAMETER );

    assert( process.start( self, directory, arguments ) );
    assert( process.running( ) );
    assert( !process.start( self, directory, arguments ) );
    assert( process.last_error( ) == ERROR_BUSY );
    finish( process );

    DWORD handles_before = 0, handles_after = 0;
    assert( GetProcessHandleCount( GetCurrentProcess( ), &handles_before ) );
    for ( int i = 0; i < 4; ++i )
    {
        assert( process.start( self, directory, arguments ) );
        finish( process );
    }
    assert( GetProcessHandleCount( GetCurrentProcess( ), &handles_after ) );
    assert( handles_before == handles_after );

    // Releasing a still-running child closes only the owned process handle.
    // A named event lets the child signal survival after the RAII scope ends.
    const std::wstring event_name = L"Local\\rave-launcher-test-" + std::to_wstring( GetCurrentProcessId( ) );
    const HANDLE survived = CreateEventW( nullptr, TRUE, FALSE, event_name.c_str( ) );
    assert( survived );
    assert( GetProcessHandleCount( GetCurrentProcess( ), &handles_before ) );
    {
        launch_support::child_process detached;
        assert( detached.start( self, directory, { L"--survive", event_name } ) );
    }
    assert( WaitForSingleObject( survived, 5000 ) == WAIT_OBJECT_0 );
    assert( GetProcessHandleCount( GetCurrentProcess( ), &handles_after ) );
    assert( handles_before == handles_after );
    CloseHandle( survived );
    std::puts( "PASS: CRT quoting roundtrip, Unicode arguments, hidden child launch, nonblocking completion, duplicate refusal, errors, stable handle count, detached child survival" );
}
