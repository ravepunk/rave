// Checks that SendInput can actually move the cursor in the current environment.
//
// The aimbot moves the cursor with SendInput using MOUSEEVENTF_MOVE |
// MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK. Under some process
// confinement that call returns success while the cursor never moves, which
// would make the aimbot silently do nothing. This checks the round trip:
// read the position, inject a move to the centre of the virtual desktop, read
// the position again.
//
// Note that keyboard injection is blocked in environments where mouse injection
// is not, so a passing result here says nothing about key injection.
//
// Build:
//   cl /nologo /std:c++20 /EHsc /O2 /Fe:tools\cursor_check.exe tools\cursor_check.cpp user32.lib
//
// Run:
//   tools\cursor_check.exe

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <cstdio>

int main( )
{
    POINT before{};
    if ( !GetCursorPos( &before ) )
    {
        std::printf( "GetCursorPos failed: %lu\n", GetLastError( ) );
        return 2;
    }

    const int virtual_x = GetSystemMetrics( SM_XVIRTUALSCREEN );
    const int virtual_y = GetSystemMetrics( SM_YVIRTUALSCREEN );
    const int virtual_w = GetSystemMetrics( SM_CXVIRTUALSCREEN );
    const int virtual_h = GetSystemMetrics( SM_CYVIRTUALSCREEN );

    std::printf( "virtual desktop: %dx%d at (%d,%d)\n", virtual_w, virtual_h, virtual_x, virtual_y );
    std::printf( "cursor before:   %ld,%ld\n", before.x, before.y );

    if ( virtual_w < 2 || virtual_h < 2 )
    {
        std::printf( "FAIL  virtual desktop is degenerate\n" );
        return 1;
    }

    // Pick a target that is not where the cursor already is: moving to the
    // current position would produce no observable change and read as a
    // failure even though injection worked.
    int target_x = virtual_x + virtual_w / 2;
    int target_y = virtual_y + virtual_h / 2;

    if ( before.x == target_x && before.y == target_y )
    {
        target_x = virtual_x + virtual_w / 4;
        target_y = virtual_y + virtual_h / 4;
    }

    const double normalised_x = ( static_cast< double >( target_x - virtual_x ) * 65535.0 ) / ( virtual_w - 1 );
    const double normalised_y = ( static_cast< double >( target_y - virtual_y ) * 65535.0 ) / ( virtual_h - 1 );

    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dx = static_cast< LONG >( normalised_x + 0.5 );
    input.mi.dy = static_cast< LONG >( normalised_y + 0.5 );
    input.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;

    const UINT sent = SendInput( 1, &input, sizeof( INPUT ) );
    if ( sent != 1 )
    {
        std::printf( "FAIL  SendInput returned %u, error %lu\n", sent, GetLastError( ) );
        return 1;
    }

    std::printf( "injected move to %d,%d\n", target_x, target_y );
    Sleep( 150 );

    POINT after{};
    if ( !GetCursorPos( &after ) )
    {
        std::printf( "GetCursorPos failed after the move: %lu\n", GetLastError( ) );
        return 2;
    }

    std::printf( "cursor after:    %ld,%ld\n", after.x, after.y );

    long error_x = after.x - target_x;
    long error_y = after.y - target_y;
    if ( error_x < 0 ) error_x = -error_x;
    if ( error_y < 0 ) error_y = -error_y;

    std::printf( "error:           %ld,%ld px\n", error_x, error_y );

    if ( after.x == before.x && after.y == before.y )
    {
        std::printf( "\nFAIL  cursor did not move; SendInput reported success but was ignored\n" );
        return 1;
    }

    if ( error_x > 1 || error_y > 1 )
    {
        std::printf( "\nFAIL  landed more than 1 px from the target\n" );
        return 1;
    }

    std::printf( "\ncursor injection verified\n" );
    return 0;
}
