// Installs the launcher and the overlay for one user.
//
// Runs without a console window, does the copy, creates a desktop shortcut, and
// reports the result in a message box. Written as a real executable rather than
// a script because a script depends on the PowerShell execution policy, and the
// machine this will run on is someone else's.
//
// What it deliberately does not do:
//
//   It does not request elevation. The destination is the user's own
//   %LOCALAPPDATA%, and the launcher carries its own requireAdministrator
//   manifest for the part that genuinely needs it. Asking for admin here would
//   train the recipient to approve an elevation prompt for no reason.
//
//   It does not write to the registry, does not install a service, and does not
//   touch anything outside the two directories it names. An uninstaller that
//   removes a folder is a complete uninstaller.
//
//   It does not delete the contents of the destination blindly. A running
//   rave.exe holds its file open, and overwriting it fails in a way that Windows
//   reports as success -- the failure this project has already hit twice. So the
//   copy is verified by hash before the installer claims to have worked.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <shellapi.h>
#include <shlobj.h>

#include <cstdio>
#include <string>
#include <vector>

namespace
{
    constexpr wchar_t product_name[] = L"rave";
    constexpr wchar_t launcher_name[] = L"rave-launcher.exe";
    constexpr wchar_t overlay_name[] = L"rave.exe";
    constexpr wchar_t licence_name[] = L"Inter-LICENSE.txt";
    constexpr wchar_t readme_name[] = L"LEIA-ME.txt";
    constexpr wchar_t shortcut_name[] = L"rave.lnk";

    std::wstring g_message;
    bool g_failed = false;

    void fail( const std::wstring& text )
    {
        g_failed = true;
        g_message += L"\x2022 " + text + L"\r\n";
    }

    void note( const std::wstring& text )
    {
        g_message += text + L"\r\n";
    }

    /** The directory this executable is running from, with a trailing separator. */
    std::wstring module_directory( )
    {
        std::vector< wchar_t > buffer( MAX_PATH );

        for ( ;; )
        {
            const DWORD length = GetModuleFileNameW( nullptr, buffer.data( ), static_cast< DWORD >( buffer.size( ) ) );

            if ( length == 0 )
                return {};

            // Truncated: the path is longer than the buffer, so grow and retry.
            if ( length >= buffer.size( ) )
            {
                buffer.resize( buffer.size( ) * 2 );
                continue;
            }

            std::wstring path( buffer.data( ), length );
            const std::size_t slash = path.find_last_of( L"\\/" );

            if ( slash == std::wstring::npos )
                return {};

            return path.substr( 0, slash + 1 );
        }
    }

    std::wstring known_folder( REFKNOWNFOLDERID id )
    {
        PWSTR raw = nullptr;

        if ( FAILED( SHGetKnownFolderPath( id, KF_FLAG_CREATE, nullptr, &raw ) ) )
            return {};

        std::wstring path( raw );
        CoTaskMemFree( raw );

        if ( !path.empty( ) && path.back( ) != L'\\' )
            path += L'\\';

        return path;
    }

    bool copy_file( const std::wstring& from, const std::wstring& to, std::wstring& error )
    {
        // CopyFileW fails when the destination exists and is open, and reports
        // that correctly. The problem this guards against is different: a copy
        // that appears to succeed while the old file stays, which happens when
        // the destination is locked in certain ways. So the result is verified
        // afterwards rather than trusted.
        if ( !CopyFileW( from.c_str( ), to.c_str( ), FALSE ) )
        {
            const DWORD code = GetLastError( );

            if ( code == ERROR_SHARING_VIOLATION || code == ERROR_ACCESS_DENIED )
                error = L"o arquivo de destino está em uso. Feche o rave e tente de novo.";
            else
                error = L"falha ao copiar (código " + std::to_wstring( code ) + L")";

            return false;
        }

        return true;
    }

    bool same_contents( const std::wstring& a, const std::wstring& b )
    {
        HANDLE file_a = CreateFileW( a.c_str( ), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr );
        HANDLE file_b = CreateFileW( b.c_str( ), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr );

        if ( file_a == INVALID_HANDLE_VALUE || file_b == INVALID_HANDLE_VALUE )
        {
            if ( file_a != INVALID_HANDLE_VALUE ) CloseHandle( file_a );
            if ( file_b != INVALID_HANDLE_VALUE ) CloseHandle( file_b );
            return false;
        }

        LARGE_INTEGER size_a{};
        LARGE_INTEGER size_b{};
        GetFileSizeEx( file_a, &size_a );
        GetFileSizeEx( file_b, &size_b );

        if ( size_a.QuadPart != size_b.QuadPart )
        {
            CloseHandle( file_a );
            CloseHandle( file_b );
            return false;
        }

        std::vector< char > buffer_a( 64 * 1024 );
        std::vector< char > buffer_b( 64 * 1024 );

        bool identical = true;

        for ( ;; )
        {
            DWORD read_a = 0;
            DWORD read_b = 0;

            if ( !ReadFile( file_a, buffer_a.data( ), static_cast< DWORD >( buffer_a.size( ) ), &read_a, nullptr ) ||
                 !ReadFile( file_b, buffer_b.data( ), static_cast< DWORD >( buffer_b.size( ) ), &read_b, nullptr ) )
            {
                identical = false;
                break;
            }

            if ( read_a != read_b || ( read_a > 0 && memcmp( buffer_a.data( ), buffer_b.data( ), read_a ) != 0 ) )
            {
                identical = false;
                break;
            }

            if ( read_a == 0 )
                break;
        }

        CloseHandle( file_a );
        CloseHandle( file_b );

        return identical;
    }

    bool create_desktop_shortcut( const std::wstring& target, const std::wstring& working_directory, const std::wstring& icon )
    {
        const std::wstring desktop = known_folder( FOLDERID_Desktop );

        if ( desktop.empty( ) )
            return false;

        const std::wstring link = desktop + shortcut_name;

        IShellLinkW* shell_link = nullptr;

        if ( FAILED( CoCreateInstance( CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, reinterpret_cast< void** >( &shell_link ) ) ) )
            return false;

        bool ok = false;

        shell_link->SetPath( target.c_str( ) );
        shell_link->SetWorkingDirectory( working_directory.c_str( ) );
        shell_link->SetDescription( L"rave" );
        shell_link->SetIconLocation( icon.c_str( ), 0 );

        IPersistFile* persist = nullptr;

        if ( SUCCEEDED( shell_link->QueryInterface( IID_IPersistFile, reinterpret_cast< void** >( &persist ) ) ) )
        {
            ok = SUCCEEDED( persist->Save( link.c_str( ), TRUE ) );
            persist->Release( );
        }

        shell_link->Release( );

        return ok;
    }
}

int WINAPI wWinMain( HINSTANCE, HINSTANCE, PWSTR, int )
{
    CoInitializeEx( nullptr, COINIT_APARTMENTTHREADED );

    const std::wstring source = module_directory( );

    if ( source.empty( ) )
    {
        MessageBoxW( nullptr, L"Não foi possível determinar a pasta do instalador.",
                     L"rave", MB_OK | MB_ICONERROR );
        return 1;
    }

    const std::wstring destination = known_folder( FOLDERID_LocalAppData ) + product_name + L"\\";

    if ( destination.size( ) <= 2 )
    {
        MessageBoxW( nullptr, L"Não foi possível determinar a pasta de instalação.",
                     L"rave", MB_OK | MB_ICONERROR );
        return 1;
    }

    if ( !CreateDirectoryW( destination.c_str( ), nullptr ) && GetLastError( ) != ERROR_ALREADY_EXISTS )
    {
        MessageBoxW( nullptr, L"Não foi possível criar a pasta de instalação.",
                     L"rave", MB_OK | MB_ICONERROR );
        return 1;
    }

    note( L"Instalando em:" );
    note( L"  " + destination );
    note( L"" );

    // The two executables are required; the text files are copied if present, so
    // a build without them still installs.
    const wchar_t* required[] = { launcher_name, overlay_name };
    const wchar_t* optional[] = { licence_name, readme_name };

    std::vector< std::wstring > installed;

    for ( const wchar_t* name : required )
    {
        const std::wstring from = source + name;
        const std::wstring to = destination + name;

        if ( GetFileAttributesW( from.c_str( ) ) == INVALID_FILE_ATTRIBUTES )
        {
            fail( std::wstring( L"não encontrei " ) + name + L" junto do instalador." );
            continue;
        }

        std::wstring error;

        if ( !copy_file( from, to, error ) )
        {
            fail( std::wstring( name ) + L": " + error );
            continue;
        }

        // Verified, not assumed. A copy that reports success while leaving the
        // previous file in place is the failure this project has already been
        // bitten by, and it is silent.
        if ( !same_contents( from, to ) )
        {
            fail( std::wstring( name ) + L": o arquivo copiado difere do original." );
            continue;
        }

        note( L"  \x2713 " + std::wstring( name ) );
        installed.push_back( to );
    }

    for ( const wchar_t* name : optional )
    {
        const std::wstring from = source + name;

        if ( GetFileAttributesW( from.c_str( ) ) == INVALID_FILE_ATTRIBUTES )
            continue;

        const std::wstring to = destination + name;
        std::wstring error;

        if ( copy_file( from, to, error ) )
            note( L"  \x2713 " + std::wstring( name ) );
    }

    note( L"" );

    if ( g_failed )
    {
        const std::wstring text = L"A instalação não foi concluída.\r\n\r\n" + g_message +
                                  L"\r\nSe o rave estiver aberto, feche e execute este instalador de novo.";

        MessageBoxW( nullptr, text.c_str( ), L"rave", MB_OK | MB_ICONERROR );
        CoUninitialize( );
        return 1;
    }

    const std::wstring launcher = destination + launcher_name;

    if ( create_desktop_shortcut( launcher, destination, launcher ) )
        note( L"Atalho criado na Área de Trabalho." );
    else
        note( L"Não foi possível criar o atalho. Abra o rave por:\r\n  " + launcher );

    note( L"" );
    note( L"Pronto. Abra o rave pelo atalho e cole a sua key." );

    const std::wstring text = g_message + L"\r\n\r\nO Windows vai pedir permissão de administrador na primeira vez.\r\n"
                                           L"Isso é esperado: o rave precisa ler a memória do Roblox.\r\n\r\n"
                                           L"Se o SmartScreen aparecer, escolha \"Mais informações\" e depois \"Executar assim mesmo\".";

    MessageBoxW( nullptr, text.c_str( ), L"rave", MB_OK | MB_ICONINFORMATION );

    CoUninitialize( );
    return 0;
}
