#ifndef ui_style_hpp
#define ui_style_hpp
#include <imgui.h>

// Palette and rounded surfaces adapted from the supplied Clean Imgui Menu.
namespace ui {
namespace colour {
constexpr unsigned window_bg=0x121418, child_bg=0x121418, header=0x202126, popup_bg=0x191b20;
constexpr unsigned text=0xf3f5f9, text_disabled=0x85878e, accent=0xf3f5f9, accent_active=0xcdd2db;
constexpr unsigned border=0x2a2d33, button=0x202227, button_hovered=0x2a2d34, button_active=0x30343c;
}
inline ImVec4 hex(unsigned value,float alpha=1) { return {float((value>>16)&255)/255,float((value>>8)&255)/255,float(value&255)/255,alpha}; }
inline ImU32 hex_u32(unsigned value,float alpha=1) {return ImGui::GetColorU32(hex(value,alpha));}
constexpr float child_padding=18, window_rounding=18, child_rounding=18, animation_speed=.10f;
inline float accent_rgba[4]={.953f,.961f,.976f,1};
inline float accent_active_rgba[4]={.80f,.82f,.86f,1};
inline void apply_accent(const float rgba[4],const float active[4]) {
 auto& s=ImGui::GetStyle();
 s.Colors[ImGuiCol_SliderGrab]={rgba[0],rgba[1],rgba[2],rgba[3]};
 s.Colors[ImGuiCol_SliderGrabActive]={active[0],active[1],active[2],active[3]};
}
inline void apply_style() {
 auto& s=ImGui::GetStyle();
 s.WindowRounding=18; s.ChildRounding=18; s.FrameRounding=8; s.GrabRounding=8; s.PopupRounding=10;
 s.ScrollbarSize=5; s.ScrollbarRounding=8; s.GrabMinSize=10;
 s.WindowBorderSize=1; s.ChildBorderSize=1; s.FrameBorderSize=0; s.PopupBorderSize=1;
 s.WindowPadding={18,18}; s.FramePadding={10,6}; s.ItemSpacing={16,9}; s.ItemInnerSpacing={8,6};
 s.CellPadding={0,0};
 auto* c=s.Colors;
 c[ImGuiCol_WindowBg]=hex(colour::window_bg); c[ImGuiCol_ChildBg]=hex(colour::child_bg);
 c[ImGuiCol_PopupBg]=hex(colour::popup_bg); c[ImGuiCol_Text]=hex(colour::text); c[ImGuiCol_TextDisabled]=hex(colour::text_disabled);
 c[ImGuiCol_Border]=hex(colour::border); c[ImGuiCol_BorderShadow]={0,0,0,0};
 c[ImGuiCol_FrameBg]=hex(colour::button); c[ImGuiCol_FrameBgHovered]=hex(colour::button_hovered); c[ImGuiCol_FrameBgActive]=hex(colour::button_active);
 c[ImGuiCol_Button]=hex(colour::button); c[ImGuiCol_ButtonHovered]=hex(colour::button_hovered); c[ImGuiCol_ButtonActive]=hex(colour::button_active);
 c[ImGuiCol_Header]=hex(colour::header); c[ImGuiCol_HeaderHovered]=hex(colour::button_hovered); c[ImGuiCol_HeaderActive]=hex(colour::button_active);
 c[ImGuiCol_CheckMark]=hex(colour::text); c[ImGuiCol_Separator]=hex(colour::border);
 c[ImGuiCol_ScrollbarBg]={0,0,0,0}; c[ImGuiCol_ScrollbarGrab]=hex(0x3b3f48); c[ImGuiCol_ScrollbarGrabHovered]=hex(0x555b65); c[ImGuiCol_ScrollbarGrabActive]=hex(0x737985);
 c[ImGuiCol_ResizeGrip]={0,0,0,0}; c[ImGuiCol_ResizeGripHovered]={0,0,0,0}; c[ImGuiCol_ResizeGripActive]={0,0,0,0};
 apply_accent(accent_rgba,accent_active_rgba);
}
}
#endif
