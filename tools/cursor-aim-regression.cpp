// Test cursor-only input without moving the actual desktop pointer.
#include <Windows.h>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <limits>
#include <features/aimbot.hpp>

bool right_down=false,show_cursor=true,info_ok=true,clip_ok=true,position_ok=true;
RECT clip_rect{0,0,1920,1080};
int moves=0,raw_moves=0,last_x=0,last_y=0;
INPUT last_input{};
UINT input_result=1;
SHORT fake_key(int key){return key==VK_RBUTTON && right_down ? SHORT(0x8000):0;}
BOOL fake_info(PCURSORINFO info){info->flags=show_cursor?CURSOR_SHOWING:0;return info_ok;}
BOOL fake_clip(LPRECT rect){*rect=clip_rect;return clip_ok;}
BOOL fake_position(int x,int y){++moves;last_x=x;last_y=y;return position_ok;}
UINT fake_input(UINT count,LPINPUT input,int size){assert(count==1 && size==sizeof(INPUT));++raw_moves;last_input=*input;return input_result;}
#define GetAsyncKeyState fake_key
#define GetCursorInfo fake_info
#define GetClipCursor fake_clip
#define SetCursorPos fake_position
#define SendInput fake_input
#include "../roblox-ext/source/features/aimbot.cpp"
#undef GetAsyncKeyState
#undef GetCursorInfo
#undef GetClipCursor
#undef SetCursorPos
#undef SendInput

// Target acquisition is not exercised by this input-only fixture.
namespace cache {std::vector<entity_t> get_snapshot(){return {};}}
namespace visibility {bool is_visible(const vector3&,const vector3&,const std::vector<std::uint64_t>&){return false;}}
bool visual_engine_t::world_to_screen_clamped(const vector3&,const matrix4&,const vector2&,vector2&){return false;}
extern "C" {long (*nt_read_virtual_mem)(HANDLE,PVOID,PVOID,SIZE_T,PSIZE_T)=nullptr;}
vector3 fixture_head{10.f,20.f,30.f};
long fixture_read(HANDLE,PVOID address,PVOID out,SIZE_T size,PSIZE_T read){
 if(address!=&fixture_head || size!=sizeof(fixture_head)) return -1;
 std::memcpy(out,address,size);*read=size;return 0;
}

int main(){
 assert(aimbot_t{}.activation_key==VK_LBUTTON);
 assert(send_mouse_move({100,100},{120,130}));
 assert(moves==1 && last_x==120 && last_y==130 && raw_moves==0);
 right_down=true; assert(!send_mouse_move({100,100},{120,130}));assert(moves==1);
 right_down=false;show_cursor=false;assert(!send_mouse_move({100,100},{120,130}));assert(moves==1);
 show_cursor=true;clip_rect={500,500,501,501};assert(!send_mouse_move({100,100},{120,130}));assert(moves==1);
 clip_rect={0,0,1920,1080};info_ok=false;assert(!send_mouse_move({100,100},{120,130}));
 info_ok=true;clip_ok=false;assert(!send_mouse_move({100,100},{120,130}));
 clip_ok=true;assert(send_mouse_move({100,100},{100,100}));assert(moves==1);
 position_ok=false;assert(!send_mouse_move({100,100},{120,130}));assert(moves==2 && raw_moves==0);
 // First person must work with a hidden, clipped cursor and RMB held.
 right_down=true;show_cursor=false;clip_rect={500,500,501,501};
 assert(send_mouse_move({500,500},{520,470},true));
 assert(moves==2 && raw_moves==1 && last_input.type==INPUT_MOUSE);
 assert(last_input.mi.dx==20 && last_input.mi.dy==-30 && last_input.mi.dwFlags==MOUSEEVENTF_MOVE);
 assert(send_mouse_move({500,500},{900,100},true));
 assert(last_input.mi.dx==64 && last_input.mi.dy==-64);
 assert(send_mouse_move({500,500},{500,500},true));assert(raw_moves==2);
 input_result=0;assert(!send_mouse_move({500,500},{510,510},true));
 // Camera proximity, not hidden cursor state, selects first person.
 g_memory.handle=CreateEventW(nullptr,FALSE,FALSE,nullptr);g_memory.base=1;
 assert(g_memory.handle);nt_read_virtual_mem=fixture_read;
 entity_t local{};local.self=true;
 bone_t head{};head.key="Head";head.primitive=reinterpret_cast<std::uint64_t>(&fixture_head)-Offsets::Primitive::Position;
 local.bones.push_back(head);
 std::vector<entity_t> entities{local};
 visual_engine_t::frame_t frame{};frame.camera_position=fixture_head;
 assert(!first_person_view(frame,entities));
 frame.has_camera=true;assert(first_person_view(frame,entities));
 frame.camera_position.x+=10.f;assert(!first_person_view(frame,entities));
 frame.camera_position=fixture_head;frame.camera_position.x=std::numeric_limits<float>::quiet_NaN();
 assert(!first_person_view(frame,entities));
 frame.camera_position=fixture_head;entities[0].self=false;assert(!first_person_view(frame,entities));
 entities[0].self=true;entities[0].bones.clear();assert(!first_person_view(frame,entities));
 g_memory.close();
 std::puts("PASS: free cursor, third-person guards, first-person relative input, bounds, API failures, camera/head detection");
}
