#ifndef ui_style_hpp
#define ui_style_hpp
#include <imgui.h>

// Palette and rounded surfaces adapted from the supplied Clean Imgui Menu.
namespace ui {
namespace colour {
constexpr unsigned window_bg=0x090A0D, child_bg=0x111318, header=0x191B21, popup_bg=0x14161B;
constexpr unsigned text=0xE8E9ED, text_disabled=0x858993, accent=0x6897F5, accent_active=0x83A9F7;
constexpr unsigned border=0x343740, button=0x1B1D23, button_hovered=0x252831, button_active=0x303541;
}
inline ImVec4 hex(unsigned value,float alpha=1) { return {float((value>>16)&255)/255,float((value>>8)&255)/255,float(value&255)/255,alpha}; }
inline ImU32 hex_u32(unsigned value,float alpha=1) {return ImGui::GetColorU32(hex(value,alpha));}
constexpr float child_padding=18, window_rounding=18, child_rounding=18, animation_speed=.10f;
inline float accent_rgba[4]={.70f,.82f,1.0f,1};
inline float accent_active_rgba[4]={.82f,.90f,1.0f,1};
inline void apply_accent(const float rgba[4],const float active[4]) {
 auto& s=ImGui::GetStyle();
 s.Colors[ImGuiCol_SliderGrab]={rgba[0],rgba[1],rgba[2],rgba[3]};
 s.Colors[ImGuiCol_SliderGrabActive]={active[0],active[1],active[2],active[3]};
}
inline void apply_style() {
 auto& s=ImGui::GetStyle();
 s.Alpha=1.0f;
 s.WindowRounding=16; s.ChildRounding=12; s.FrameRounding=8; s.GrabRounding=8; s.PopupRounding=10;
 s.ScrollbarSize=5; s.ScrollbarRounding=8; s.GrabMinSize=10;
 s.WindowBorderSize=1; s.ChildBorderSize=1; s.FrameBorderSize=0; s.PopupBorderSize=1;
 s.WindowPadding={16,16}; s.FramePadding={10,6}; s.ItemSpacing={12,9}; s.ItemInnerSpacing={8,6};
 s.CellPadding={0,0};
 auto* c=s.Colors;
 c[ImGuiCol_WindowBg]=hex(colour::window_bg,.96f); c[ImGuiCol_ChildBg]=hex(colour::child_bg,.98f);
 c[ImGuiCol_PopupBg]=hex(colour::popup_bg,.96f); c[ImGuiCol_Text]=hex(colour::text); c[ImGuiCol_TextDisabled]=hex(colour::text_disabled);
 c[ImGuiCol_Border]=hex(colour::border,.20f); c[ImGuiCol_BorderShadow]={0,0,0,0};
 c[ImGuiCol_FrameBg]=hex(colour::button,.76f); c[ImGuiCol_FrameBgHovered]=hex(colour::button_hovered,.88f); c[ImGuiCol_FrameBgActive]=hex(colour::button_active,.94f);
 c[ImGuiCol_Button]=hex(colour::button,.74f); c[ImGuiCol_ButtonHovered]=hex(colour::button_hovered,.88f); c[ImGuiCol_ButtonActive]=hex(colour::button_active,.94f);
 c[ImGuiCol_Header]=hex(colour::header,.76f); c[ImGuiCol_HeaderHovered]=hex(colour::button_hovered,.88f); c[ImGuiCol_HeaderActive]=hex(colour::button_active,.94f);
 c[ImGuiCol_CheckMark]=hex(colour::text); c[ImGuiCol_Separator]=hex(colour::border);
 c[ImGuiCol_ScrollbarBg]={0,0,0,0}; c[ImGuiCol_ScrollbarGrab]=hex(0x3b3f48); c[ImGuiCol_ScrollbarGrabHovered]=hex(0x555b65); c[ImGuiCol_ScrollbarGrabActive]=hex(0x737985);
 c[ImGuiCol_ResizeGrip]={0,0,0,0}; c[ImGuiCol_ResizeGripHovered]={0,0,0,0}; c[ImGuiCol_ResizeGripActive]={0,0,0,0};
 apply_accent(accent_rgba,accent_active_rgba);
}
}
#endif
