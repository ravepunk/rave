#include <cassert>
#include <cstdio>
#include <imgui_internal.h>
#include <features/chams.hpp>

// This fixture tests only the projected renderer; remote reads and game-camera
// projection are deliberately unavailable so the test cannot touch a live game.
extern "C" { long (*nt_read_virtual_mem)(HANDLE,PVOID,PVOID,SIZE_T,PSIZE_T)=nullptr; }
bool visual_engine_t::world_to_screen_clamped(const vector3&, const matrix4&, const vector2&, vector2&) { return false; }

int main() {
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(800,600);
    unsigned char* pixels; int width, height;
    io.Fonts->GetTexDataAsRGBA32(&pixels,&width,&height);
    ImGui::NewFrame();
    ImGui::Begin("test");
    auto* draw = ImGui::GetWindowDrawList();
    chams_t settings;
    chams_t::projected_part_t part{};
    part.count = 4;
    part.corners[0] = ImVec2(80,80); part.corners[1] = ImVec2(120,80);
    part.corners[2] = ImVec2(120,120); part.corners[3] = ImVec2(80,120);
    const auto vertices = [&](chams_t config, bool head) {
        part.head = head;
        const int before = draw->VtxBuffer.Size;
        config.render_projected(draw,{part});
        return draw->VtxBuffer.Size-before;
    };
    assert(vertices(settings,false)==0);
    settings.enabled=true; settings.outline=false;
    assert(vertices(settings,false)>0);
    settings.skip_head=true;
    assert(vertices(settings,true)==0);
    assert(vertices(settings,false)>0);
    settings.fill=false; settings.outline=true;
    assert(vertices(settings,false)>0);
    settings.outline=false;
    assert(vertices(settings,false)==0);
    settings.fill=true; settings.fill_colour[0]=1; settings.fill_colour[1]=0; settings.fill_colour[2]=0; settings.fill_colour[3]=1;
    const int before=draw->VtxBuffer.Size;
    assert(vertices(settings,false)>0);
    bool red=false;
    for(int i=before;i<draw->VtxBuffer.Size;++i)
        if(draw->VtxBuffer[i].col == IM_COL32(255,0,0,255)) red=true;
    assert(red);
    ImGui::End(); ImGui::Render(); ImGui::DestroyContext();
    std::puts("PASS: shared chams renderer: enable, fill, outline, skip head, selected colour");
}

