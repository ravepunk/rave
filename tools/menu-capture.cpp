#define IMGUI_DEFINE_MATH_OPERATORS
// Render production menu pages offscreen with DX11 WARP. No game attachment.
#include <fstream>
#include <vector>
#include <stdexcept>
#include <d3d11.h>
#include <overlay/dependencies/imgui/imgui_impl_dx11.h>
#include <overlay/assets/font_inter_medium.h>
#include "../roblox-ext/source/overlay/menu.cpp"

void check(HRESULT result) { if(FAILED(result)) throw std::runtime_error("DX11 capture failed"); }
int main() try {
 ID3D11Device* device=nullptr; ID3D11DeviceContext* context=nullptr;
 check(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&context));
 D3D11_TEXTURE2D_DESC desc{}; desc.Width=1280;desc.Height=900;desc.MipLevels=1;desc.ArraySize=1;desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.SampleDesc.Count=1;desc.Usage=D3D11_USAGE_DEFAULT;desc.BindFlags=D3D11_BIND_RENDER_TARGET;
 ID3D11Texture2D* texture=nullptr; check(device->CreateTexture2D(&desc,nullptr,&texture));
 ID3D11RenderTargetView* target=nullptr;check(device->CreateRenderTargetView(texture,nullptr,&target));
 desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
 ID3D11Texture2D* staging=nullptr;check(device->CreateTexture2D(&desc,nullptr,&staging));
 ImGui::CreateContext(); auto& io=ImGui::GetIO();io.IniFilename=nullptr;io.DisplaySize={1280,900};io.DeltaTime=1.f/60;
 ImFontConfig cfg{};cfg.FontDataOwnedByAtlas=false;
 io.Fonts->AddFontFromMemoryTTF(font_inter_medium,sizeof(font_inter_medium),14,&cfg);
 ui::apply_style(); ImGui_ImplDX11_Init(device,context);
 chams.enabled=true;
 for(int page=0;page<4;++page) {
  g_current_tab=page;
  for(int frame=0;frame<4;++frame) {
   ImGui_ImplDX11_NewFrame(); ImGui::NewFrame(); menu::render();ImGui::Render();
   if(ImGui::GetCurrentContext()->ErrorCountCurrentFrame) return 2;
   const float clear[]={.105f,.12f,.15f,1};context->OMSetRenderTargets(1,&target,nullptr);context->ClearRenderTargetView(target,clear);
   ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
  }
  context->CopyResource(staging,texture);D3D11_MAPPED_SUBRESOURCE mapped{};check(context->Map(staging,0,D3D11_MAP_READ,0,&mapped));
  BITMAPFILEHEADER file{};file.bfType=0x4D42;file.bfOffBits=sizeof(file)+sizeof(BITMAPINFOHEADER);file.bfSize=file.bfOffBits+1280*900*4;
  BITMAPINFOHEADER info{};info.biSize=sizeof(info);info.biWidth=1280;info.biHeight=-900;info.biPlanes=1;info.biBitCount=32;info.biCompression=BI_RGB;
  std::ofstream out("tools/menu-page-"+std::to_string(page)+".bmp",std::ios::binary);out.write(reinterpret_cast<char*>(&file),sizeof(file));out.write(reinterpret_cast<char*>(&info),sizeof(info));
  std::vector<unsigned char> row(1280*4);
  for(int y=0;y<900;++y) {auto* src=static_cast<unsigned char*>(mapped.pData)+y*mapped.RowPitch; for(int x=0;x<1280;++x) {row[4*x]=src[4*x+2];row[4*x+1]=src[4*x+1];row[4*x+2]=src[4*x];row[4*x+3]=255;}out.write(reinterpret_cast<char*>(row.data()),row.size());}
  context->Unmap(staging,0);
 }
 const auto frame_menu = [&]() {
  ImGui_ImplDX11_NewFrame(); ImGui::NewFrame(); menu::render(); ImGui::Render();
  if(ImGui::GetCurrentContext()->ErrorCountCurrentFrame) throw std::runtime_error("ImGui frame error");
 };
 const auto click = [&](float x,float y) {
  io.AddMousePosEvent(x,y); frame_menu();
  io.AddMouseButtonEvent(0,true); frame_menu();
  io.AddMouseButtonEvent(0,false); frame_menu();
 };
 g_current_tab=0; for(int i=0;i<4;++i) frame_menu();
 const bool previous=aimbot.enabled;
 click(594,266);
 if(aimbot.enabled==previous) throw std::runtime_error("Toggle did not update state");
 const float smooth=aimbot.smoothness;
 click(900,284);
 if(aimbot.smoothness==smooth) throw std::runtime_error("Slider did not update state");
 click(550,114);
 if(g_current_tab!=1) throw std::runtime_error("Navigation did not select Visuals");
 for(int i=0;i<4;++i) frame_menu();
 const bool fill=chams.fill;
 click(946,303);
 if(chams.fill!=fill || ImGui::GetCurrentContext()->OpenPopupStack.Size==0) throw std::runtime_error("Colour swatch toggled fill or failed to open");
 io.AddKeyEvent(ImGuiKey_Escape,true);frame_menu();io.AddKeyEvent(ImGuiKey_Escape,false);frame_menu();
 ImGui::ClosePopupToLevel(0,true); frame_menu();
 const bool showing=preview.enabled;
 click(656,792);
 if(preview.enabled==showing) throw std::runtime_error("Preview dock did not update state");
 io.DisplaySize={1024,720};frame_menu();
 std::puts("PASS: toggle, slider, navigation, independent colour popup, preview dock, 1024x720 layout");
 ImGui_ImplDX11_Shutdown();ImGui::DestroyContext();
 staging->Release();target->Release();texture->Release();context->Release();device->Release();
 std::puts("PASS: four production menu pages rendered with DX11 WARP");
}
catch(const std::exception& error) {std::fprintf(stderr,"FAIL: %s\n",error.what());return 3;}


