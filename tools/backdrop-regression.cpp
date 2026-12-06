#include <cstdio>
#include <overlay/menu_backdrop.hpp>
#pragma comment(lib,"dwmapi.lib")
#pragma comment(lib,"user32.lib")

int main() {
 HWND overlay=CreateWindowExW(WS_EX_TOPMOST|WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"STATIC",L"Backdrop test",WS_POPUP,40,40,320,220,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
 if(!overlay) return 1;
 const HWND focus=GetForegroundWindow();
 ShowWindow(overlay,SW_SHOWNOACTIVATE);
 menu_backdrop_t backdrop;
 backdrop.sync(overlay,true);
 const HWND blur=backdrop.window();
 const auto require=[](bool ok,const char* step){if(!ok){std::fprintf(stderr,"FAIL: %s error=%lu\n",step,GetLastError());return false;}return true;};
 bool ok=require(blur&&IsWindowVisible(blur),"compositor backdrop creation");
 RECT a{},b{};GetWindowRect(overlay,&a);GetWindowRect(blur,&b);
 ok=require(EqualRect(&a,&b),"matching bounds")&&ok;
 ok=require(GetForegroundWindow()==focus,"no focus change")&&ok;
 ok=require(SendMessageW(blur,WM_NCHITTEST,0,0)==HTTRANSPARENT,"transparent hit test")&&ok;
 ok=require(GetWindow(blur,GW_HWNDPREV)==overlay,"backdrop below overlay")&&ok;
 backdrop.sync(overlay,false);ok=require(!IsWindowVisible(blur),"hide on menu close")&&ok;
 SetWindowPos(overlay,nullptr,55,55,360,260,SWP_NOACTIVATE|SWP_NOZORDER);
 backdrop.sync(overlay,true);GetWindowRect(overlay,&a);GetWindowRect(blur,&b);
 ok=require(EqualRect(&a,&b)&&IsWindowVisible(blur),"resize and reopen")&&ok;
 backdrop.reset();ok=require(!IsWindow(blur),"cleanup")&&ok;
 DestroyWindow(overlay);
 if(ok)std::puts("PASS: native compositor, z-order, no activation, transparent hit-test, open/close, resize, cleanup");
 return ok?0:1;
}
