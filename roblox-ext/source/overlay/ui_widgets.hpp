#ifndef ui_widgets_hpp
#define ui_widgets_hpp
#ifndef IMGUI_DEFINE_MATH_OPERATORS
#define IMGUI_DEFINE_MATH_OPERATORS
#endif
#include <imgui.h>
#include <imgui_internal.h>
#include <algorithm>
#include <cmath>
#include <vector>
#include "ui_style.hpp"
#undef min
#undef max

namespace ui {
inline void forget_colour_states() {}
inline float animation_blend() {return 1-std::exp(-ImGui::GetIO().DeltaTime/animation_speed);}
inline void surface(ImDrawList* draw,ImVec2 p,ImVec2 size,float radius=18) {
 for(int i=8;i>0;--i) draw->AddRect(p-ImVec2(float(i),float(i)*.4f),p+size+ImVec2(float(i),float(i)),IM_COL32(3,10,22,6),radius+i,0,float(i));
 draw->AddRectFilled(p,p+size,ImGui::GetColorU32(ImGuiCol_ChildBg),radius);
 draw->AddRect(p,p+size,ImGui::GetColorU32(ImGuiCol_Border),radius);
 // A soft inner rim and narrow top reflection make the translucent panel read
 // as glass instead of a flat, transparent box.
 draw->AddRect(p+ImVec2(.5f,.5f),p+size-ImVec2(.5f,.5f),IM_COL32(190,220,255,31),radius-.5f,0,1.0f);
 draw->AddLine(p+ImVec2(radius,1.5f),p+ImVec2(size.x-radius,1.5f),IM_COL32(226,240,255,38),1.0f);
}
inline bool checkbox(const char* label,bool* value,bool colour=false) {
 auto* w=ImGui::GetCurrentWindow(); if(w->SkipItems) return false;
 const ImVec2 pos=ImGui::GetCursorScreenPos();
 const float width=ImGui::GetContentRegionAvail().x;
 ImGui::PushID(label);
 if(colour) ImGui::SetCursorScreenPos(pos+ImVec2(width-38,0));
 bool pressed=ImGui::InvisibleButton("##toggle",ImVec2(colour?38:width,26));
 if(colour && ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(pos,pos+ImVec2(width-86,26)) && ImGui::IsMouseClicked(0)) pressed=true;
 if(pressed) {*value=!*value; ImGui::MarkItemEdited(ImGui::GetItemID());}
 auto* storage=ImGui::GetStateStorage(); const auto id=ImGui::GetItemID();
 const float previous=storage->GetFloat(id,*value?1.f:0.f);
 const float t=ImLerp(previous,*value?1.f:0.f,animation_blend()); storage->SetFloat(id,t);
 const ImVec2 track=pos+ImVec2(width-38,3);
 const ImVec4 off=hex(0x2B3B50), on=ImGui::GetStyleColorVec4(ImGuiCol_SliderGrab);
 w->DrawList->AddRectFilled(track,track+ImVec2(38,20),ImGui::GetColorU32(ImLerp(off,on,t)),10);
 w->DrawList->AddCircleFilled(track+ImVec2(10+18*t,10),7,IM_COL32(27,29,34,255));
 ImGui::RenderTextEllipsis(w->DrawList,pos+ImVec2(0,5),pos+ImVec2(width-(colour?86:46),25),pos.x+width-(colour?86:46),label,nullptr,nullptr);
 if(colour) ImGui::SetCursorScreenPos(ImVec2(pos.x,pos.y+26+ImGui::GetStyle().ItemSpacing.y));
 ImGui::PopID(); return pressed;
}
inline void colour_toggle(const char* label,bool* value,const char* id,float rgba[4]) {
 const ImVec2 pos=ImGui::GetCursorScreenPos(); const float width=ImGui::GetContentRegionAvail().x;
 checkbox(label,value,true);
 const ImVec2 next=ImGui::GetCursorScreenPos();
 ImGui::SetCursorScreenPos(pos+ImVec2(width-78,2));
 ImGui::ColorEdit4(id,rgba,ImGuiColorEditFlags_NoInputs|ImGuiColorEditFlags_NoLabel|ImGuiColorEditFlags_AlphaPreviewHalf);
 ImGui::SetCursorScreenPos(next);
}
inline void separator_text(const char* label,float=1) {
 ImGui::Dummy(ImVec2(0,5));
 ImGui::TextColored(ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled),"%s",label);
 ImGui::Dummy(ImVec2(0,2));
}
inline bool slider_float(const char* label,float* value,float minimum,float maximum,const char* format="%.1f") {
 if(ImGui::GetCurrentWindow()->SkipItems) return false;
 const ImVec2 p=ImGui::GetCursorScreenPos(); const float width=ImGui::GetContentRegionAvail().x;
 ImGui::PushID(label);
 ImGui::InvisibleButton("##slider",ImVec2(width,44));
 bool changed=false;
 if(ImGui::IsItemActive()&&ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
  const float next=minimum+(maximum-minimum)*ImClamp((ImGui::GetIO().MousePos.x-p.x-5)/(width-10),0.f,1.f);
  changed=next!=*value; *value=next;
 }
 if(ImGui::IsItemFocused()) {
  const float step=(maximum-minimum)*.01f;
  if(ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) {*value=std::max(minimum,*value-step); changed=true;}
  if(ImGui::IsKeyPressed(ImGuiKey_RightArrow)) {*value=std::min(maximum,*value+step); changed=true;}
 }
 if(changed) ImGui::MarkItemEdited(ImGui::GetItemID());
 auto* draw=ImGui::GetWindowDrawList(); char text[64]; ImFormatString(text,64,format,*value);
 draw->AddText(p,ImGui::GetColorU32(ImGuiCol_TextDisabled),label);
 draw->AddText(ImVec2(p.x+width-ImGui::CalcTextSize(text).x,p.y),ImGui::GetColorU32(ImGuiCol_TextDisabled),text);
 const float ratio=ImClamp((*value-minimum)/(maximum-minimum),0.f,1.f);
 const float x=p.x+5+ratio*(width-10), y=p.y+31;
 draw->AddRectFilled(ImVec2(p.x+5,y-2),ImVec2(p.x+width-5,y+2),hex_u32(0x2A3A50),2);
 draw->AddRectFilled(ImVec2(p.x+5,y-2),ImVec2(x,y+2),ImGui::GetColorU32(ImGuiCol_SliderGrab),2);
 draw->AddCircleFilled(ImVec2(x,y),6,ImGui::GetColorU32(ImGuiCol_SliderGrab));
 draw->AddCircleFilled(ImVec2(x,y),2,hex_u32(0x24262c));
 ImGui::PopID(); return changed;
}
inline bool slider_int(const char* label,int* value,int minimum,int maximum,const char* format="%d") {
 char text[64]; ImFormatString(text,64,format,*value);
 float v=float(*value); const bool changed=slider_float(label,&v,float(minimum),float(maximum),text);
 if(changed)*value=int(std::lround(v)); return changed;
}
inline bool combo(const char* label,int* index,const std::vector<const char*>& items) {
 ImGui::PushID(label); ImGui::BeginGroup();
 const float width=ImGui::GetContentRegionAvail().x; const ImVec2 pos=ImGui::GetCursorScreenPos();
 ImGui::AlignTextToFramePadding(); ImGui::TextDisabled("%s",label);
 ImGui::SameLine(); ImGui::SetCursorScreenPos(ImVec2(pos.x+width-std::min(154.f,width*.55f),pos.y));
 ImGui::SetNextItemWidth(std::min(154.f,width*.55f));
 const char* current=*index>=0&&*index<int(items.size())?items[*index]:""; bool changed=false;
 if(ImGui::BeginCombo("##combo",current)) {
  for(int i=0;i<int(items.size());++i) {if(ImGui::Selectable(items[i],*index==i)){*index=i;changed=true;} if(*index==i)ImGui::SetItemDefaultFocus();}
  ImGui::EndCombo();
 }
 ImGui::EndGroup(); ImGui::PopID(); return changed;
}
inline bool tab(const char* label,int* current,int index,ImDrawFlags,const ImVec2& size) {
 const ImVec2 p=ImGui::GetCursorScreenPos();
 ImGui::PushID(label); const bool pressed=ImGui::InvisibleButton("##tab",size); if(pressed)*current=index;
 const bool active=*current==index; auto* draw=ImGui::GetWindowDrawList();
 if(active||ImGui::IsItemHovered())draw->AddRectFilled(p,p+size,hex_u32(active?0x496B95:0x2D4868,active?.48f:.34f),size.y*.5f);
 if(active)draw->AddRect(p,p+size,hex_u32(0xB9D9FF,.24f),size.y*.5f);
 const ImVec2 text=ImGui::CalcTextSize(label);
 draw->AddText(p+(size-text)*.5f,ImGui::GetColorU32(active?ImGuiCol_Text:ImGuiCol_TextDisabled),label);
 ImGui::PopID(); return pressed;
}
inline bool nav_item(const char* label,int* current,int index,const ImVec2& size) {
 ImGui::SetCursorPosX(14);
 const ImVec2 p=ImGui::GetCursorScreenPos();
 ImGui::PushID(label);
 const bool pressed=ImGui::InvisibleButton("##nav",size);
 if(pressed)*current=index;
 const bool active=*current==index;
 auto* draw=ImGui::GetWindowDrawList();
 if(active||ImGui::IsItemHovered())draw->AddRectFilled(p,p+size,hex_u32(active?0x20232A:0x17191F),7);
 draw->AddCircleFilled(p+ImVec2(15,size.y*.5f),3.5f,hex_u32(active?colour::accent:0x555862));
 draw->AddText(p+ImVec2(29,(size.y-ImGui::GetTextLineHeight())*.5f),
     ImGui::GetColorU32(active?ImGuiCol_Text:ImGuiCol_TextDisabled),label);
 ImGui::PopID();
 return pressed;
}
inline void nav_section(const char* label) {
 ImGui::SetCursorPosX(18);
 ImGui::Dummy(ImVec2(0,10));
 ImGui::SetCursorPosX(18);
 ImGui::TextDisabled("%s",label);
 ImGui::SetCursorPosX(18);
 ImGui::Dummy(ImVec2(0,3));
}
inline void subtabs(const std::vector<const char*>& labels,int& current) {
 const float width=116; ImGui::BeginGroup();
 for(int i=0;i<int(labels.size());++i) {if(i)ImGui::SameLine(0,4);tab(labels[i],&current,i,0,ImVec2(width,30));}
 ImGui::EndGroup();
}
inline bool button(const char* label,const ImVec2& size=ImVec2(0,0)) {return ImGui::Button(label,size);}
inline bool begin_child(const char* label,const ImVec2& size=ImVec2(0,0)) {
 ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(18,18));
 const bool visible=ImGui::BeginChild(label,size,ImGuiChildFlags_AlwaysUseWindowPadding|ImGuiChildFlags_AutoResizeY|ImGuiChildFlags_Borders,ImGuiWindowFlags_NoScrollbar);
 if(!visible) {ImGui::EndChild();ImGui::PopStyleVar();return false;}
 ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+ImGui::GetContentRegionAvail().x);
 ImGui::TextUnformatted(label); ImGui::Dummy(ImVec2(0,5));
 return true;
}
inline void end_child() {
 const ImVec2 pos=ImGui::GetWindowPos(),size=ImGui::GetWindowSize();
 ImGui::PopTextWrapPos();ImGui::EndChild();ImGui::PopStyleVar();
 surface(ImGui::GetWindowDrawList(),pos,size,18);
}
}
#endif
