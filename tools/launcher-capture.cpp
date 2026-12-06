// Exercises the production launcher UI offscreen. No desktop or process control.
#ifdef NDEBUG
#error launcher-capture must be compiled with assertions enabled
#endif

#include <Windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_impl_dx11.h>
#include "../roblox-ext/source/overlay/assets/font_inter_medium.h"
#include "../launcher/launcher_ui.hpp"

namespace
{
    using Microsoft::WRL::ComPtr;
    using action = launcher_ui::action;

    void check( HRESULT result )
    {
        if ( FAILED( result ) )
            throw std::runtime_error( "DX11 WARP operation failed" );
    }

    class capture_fixture
    {
    public:
        capture_fixture( )
        {
            check( D3D11CreateDevice( nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0,
                                     D3D11_SDK_VERSION, &device_, nullptr, &context_ ) );
            ImGui::CreateContext( );
            auto& io = ImGui::GetIO( );
            io.IniFilename = nullptr;
            io.DisplaySize = { launcher_ui::design_width, launcher_ui::design_height };
            io.DeltaTime = 1.f / 60.f;
            ImFontConfig font{};
            font.FontDataOwnedByAtlas = false;
            assert( io.Fonts->AddFontFromMemoryTTF( font_inter_medium, sizeof( font_inter_medium ), 16.f, &font ) );
            launcher_ui::apply_style( );
            assert( ImGui_ImplDX11_Init( device_.Get( ), context_.Get( ) ) );
        }

        ~capture_fixture( )
        {
            ImGui_ImplDX11_Shutdown( );
            ImGui::DestroyContext( );
        }

        action frame( launcher_ui::state& model )
        {
            ImGui_ImplDX11_NewFrame( );
            ImGui::NewFrame( );
            const action intent = launcher_ui::render( model );
            ImGui::Render( );
            assert( ImGui::GetCurrentContext( )->ErrorCountCurrentFrame == 0 );
            const auto* data = ImGui::GetDrawData( );
            assert( data && data->TotalVtxCount > 0 && data->TotalIdxCount > 0 );
            for ( int i = 0; i < data->CmdListsCount; ++i )
                for ( const auto& vertex : data->CmdLists[i]->VtxBuffer )
                    assert( std::isfinite( vertex.pos.x ) && std::isfinite( vertex.pos.y ) );
            return intent;
        }

        void settle( launcher_ui::state& model )
        {
            for ( int i = 0; i < 3; ++i )
                assert( frame( model ) == action::none );
        }

        action click( launcher_ui::state& model, float x, float y )
        {
            auto& io = ImGui::GetIO( );
            io.AddMousePosEvent( x, y );
            frame( model );
            io.AddMouseButtonEvent( 0, true );
            action intent = frame( model );
            io.AddMouseButtonEvent( 0, false );
            const action released = frame( model );
            return released != action::none ? released : intent;
        }

        action enter( launcher_ui::state& model )
        {
            auto& io = ImGui::GetIO( );
            io.AddKeyEvent( ImGuiKey_Enter, true );
            action intent = frame( model );
            io.AddKeyEvent( ImGuiKey_Enter, false );
            const action released = frame( model );
            return released != action::none ? released : intent;
        }

        void save( const char* path )
        {
            const auto& io = ImGui::GetIO( );
            const UINT width = static_cast< UINT >( std::lround( io.DisplaySize.x ) );
            const UINT height = static_cast< UINT >( std::lround( io.DisplaySize.y ) );
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = width;
            desc.Height = height;
            desc.MipLevels = 1;
            desc.ArraySize = 1;
            desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            desc.SampleDesc.Count = 1;
            desc.Usage = D3D11_USAGE_DEFAULT;
            desc.BindFlags = D3D11_BIND_RENDER_TARGET;
            ComPtr< ID3D11Texture2D > texture;
            check( device_->CreateTexture2D( &desc, nullptr, &texture ) );
            ComPtr< ID3D11RenderTargetView > target;
            check( device_->CreateRenderTargetView( texture.Get( ), nullptr, &target ) );
            desc.Usage = D3D11_USAGE_STAGING;
            desc.BindFlags = 0;
            desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            ComPtr< ID3D11Texture2D > staging;
            check( device_->CreateTexture2D( &desc, nullptr, &staging ) );
            auto* render_target = target.Get( );
            context_->OMSetRenderTargets( 1, &render_target, nullptr );
            const float clear[]{ .04f, .06f, .09f, 1.f };
            context_->ClearRenderTargetView( target.Get( ), clear );
            ImGui_ImplDX11_RenderDrawData( ImGui::GetDrawData( ) );
            context_->CopyResource( staging.Get( ), texture.Get( ) );
            D3D11_MAPPED_SUBRESOURCE mapped{};
            check( context_->Map( staging.Get( ), 0, D3D11_MAP_READ, 0, &mapped ) );

            BITMAPFILEHEADER file{};
            file.bfType = 0x4d42;
            file.bfOffBits = sizeof( file ) + sizeof( BITMAPINFOHEADER );
            file.bfSize = file.bfOffBits + width * height * 4;
            BITMAPINFOHEADER info{};
            info.biSize = sizeof( info );
            info.biWidth = static_cast< LONG >( width );
            info.biHeight = -static_cast< LONG >( height );
            info.biPlanes = 1;
            info.biBitCount = 32;
            info.biCompression = BI_RGB;
            std::ofstream out( path, std::ios::binary );
            out.write( reinterpret_cast< char* >( &file ), sizeof( file ) );
            out.write( reinterpret_cast< char* >( &info ), sizeof( info ) );
            std::vector< unsigned char > row( width * 4 );
            for ( UINT y = 0; y < height; ++y )
            {
                const auto* source = static_cast< const unsigned char* >( mapped.pData ) + y * mapped.RowPitch;
                for ( UINT x = 0; x < width; ++x )
                {
                    row[x * 4] = source[x * 4 + 2];
                    row[x * 4 + 1] = source[x * 4 + 1];
                    row[x * 4 + 2] = source[x * 4];
                    row[x * 4 + 3] = 255;
                }
                out.write( reinterpret_cast< char* >( row.data( ) ), row.size( ) );
            }
            context_->Unmap( staging.Get( ), 0 );
            context_->OMSetRenderTargets( 0, nullptr, nullptr );
            if ( !out )
                throw std::runtime_error( "Unable to write capture" );
        }

    private:
        ComPtr< ID3D11Device > device_;
        ComPtr< ID3D11DeviceContext > context_;
    };
}

int main( ) try
{
    bool assertions_active = false;
    assert( ( assertions_active = true ) );
    if ( !assertions_active )
        throw std::runtime_error( "Assertions are disabled" );

    capture_fixture capture;
    licensing::unconfigured_provider provider;
    licensing::access_model access( provider );
    launcher_ui::state model{ access };
    capture.settle( model );
    capture.save( "tools/launcher-page.bmp" );

    assert( !model.show_key );
    assert( capture.click( model, 71, 375 ) == action::none );
    assert( model.show_key );
    assert( capture.click( model, 91, 325 ) == action::none );
    ImGui::GetIO( ).AddInputCharactersUTF8( "test-invalid-key" );
    capture.frame( model );
    assert( std::string( model.key.data( ) ) == "test-invalid-key" );
    assert( capture.enter( model ) == action::validate );
    model.attempted = true;
    assert( !model.access.validate( model.key.data( ) ) );
    assert( model.access.current( ).state == licensing::status::not_configured );

    // The "Validar key" button that used to sit here is gone: with it, this panel
    // had two controls doing the same thing. The coordinate is still clicked to
    // assert that nothing responds there now, so a future change that quietly puts
    // a second validating control back is caught rather than merely not noticed.
    assert( capture.click( model, 371, 375 ) == action::none );

    capture.settle( model );
    capture.save( "tools/launcher-page-error.bmp" );

    // This model was built with development access on, so the primary button is
    // already in its "start" state and launches. The licensed path, where the same
    // button validates instead, is asserted further down with a model that has
    // development access off.
    assert( capture.click( model, 241, 490 ) == action::launch );

    model.running = true;
    capture.settle( model );
    assert( capture.click( model, 241, 490 ) == action::none );
    model.running = false;
    model.product_available = false;
    capture.settle( model );
    assert( capture.click( model, 241, 490 ) == action::none );

    licensing::access_model production_access( provider, false );
    launcher_ui::state production{ production_access };
    capture.settle( production );
    assert( !production.access.can_launch( ) );
    assert( capture.click( production, 241, 490 ) == action::none );

    // The primary button validates first; it never emits an unlicensed launch.
    constexpr char invalid_fixture[] = "fixture-invalid-key";
    std::copy_n(invalid_fixture, sizeof(invalid_fixture), production.key.data());
    capture.settle( production );
    assert( capture.click( production, 241, 490 ) == action::validate );
    assert( !production.access.can_launch( ) );
    production.key.fill( '\0' );
    capture.settle( production );

    // With the key field empty there is nothing to validate, so the primary button
    // stays inert rather than calling the provider with an empty string.
    assert( capture.click( production, 241, 490 ) == action::none );

    // And the old "Validar key" button is gone. Clicking where it was must not
    // validate, which is what keeps a second validating control from creeping
    // back unnoticed.
    assert( capture.click( production, 371, 375 ) == action::none );

    assert( !production.access.validate( "test-invalid-key" ) );
    assert( production.access.current( ).state == licensing::status::not_configured );
    production.attempted = true;
    capture.settle( production );
    assert( capture.click( production, 241, 490 ) == action::none );

    for ( const float scale : { 1.25f, .75f } )
    {
        ImGui::GetIO( ).DisplaySize = { launcher_ui::design_width * scale, launcher_ui::design_height * scale };
        model.product_available = true;
        model.attempted = false;
        capture.settle( model );
        assert( capture.click( model, 241.f * scale, 490.f * scale ) == action::launch );
    }
    std::puts( "PASS: production launcher rendered with DX11 WARP, show key, text input, Enter validation, single validating control, development launch, running/missing-product/production guards, 125%/75% layout; assertions active" );
    std::puts( "CAPTURE: tools/launcher-page.bmp, tools/launcher-page-error.bmp (480x610)" );
    return 0;
}
catch ( const std::exception& error )
{
    std::fprintf( stderr, "FAIL: %s\n", error.what( ) );
    return 1;
}
