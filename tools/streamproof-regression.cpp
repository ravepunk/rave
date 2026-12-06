#include <overlay/overlay.hpp>
#include <overlay/menu_backdrop.hpp>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
struct streamproof_fixture {
 static void apply(overlay_t& overlay) { overlay.apply_streamproof(); }
};
int main() {
 _putenv_s("ROBLOX_EXT_WINDOWED","1");
 auto& overlay=g_overlay;
 if(!overlay.init()) { std::puts("FAIL: production overlay init");overlay.shutdown();return 1; }
 const LONG_PTR style=GetWindowLongPtrW(overlay.hwnd,GWL_EXSTYLE);
 bool ok=true;
 for(bool enabled : {true,false,true}) {
  overlay.streamproof=enabled;
  streamproof_fixture::apply(overlay);
  DWORD actual=0;
  bool pass=GetWindowDisplayAffinity(overlay.hwnd,&actual) && actual==(enabled?WDA_EXCLUDEFROMCAPTURE:WDA_NONE)
      && overlay.streamproof_applied==enabled && overlay.streamproof_error==0
      && GetWindowLongPtrW(overlay.hwnd,GWL_EXSTYLE)==style;
  std::printf("production DComp: requested=%d actual=0x%lX error=%lu %s\n",enabled,actual,overlay.streamproof_error,pass?"PASS":"FAIL");
  ok=pass&&ok;
 }
 menu_backdrop_t blur;
 blur.sync(overlay.hwnd,true,true);
 DWORD affinity=0;
 bool blur_ok=blur.window()&&GetWindowDisplayAffinity(blur.window(),&affinity)&&affinity==WDA_EXCLUDEFROMCAPTURE;
 ok=blur_ok&&ok;
 std::printf("blur capture exclusion: %s\n",blur_ok?"PASS":"FAIL");
 blur.sync(overlay.hwnd,true,false);
 ok=GetWindowDisplayAffinity(blur.window(),&affinity)&&affinity==WDA_NONE&&ok;
 blur.reset();
 overlay.shutdown();
 std::puts(ok?"PASS: real overlay, toggle/readback, unchanged click-through styles, blur on/off, cleanup":"FAIL: capture affinity");
 return ok?0:1;
}
