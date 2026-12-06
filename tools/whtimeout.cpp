#include <windows.h>
#include <winhttp.h>
#include <cstdio>
int main() {
    HINTERNET s = WinHttpOpen(L"probe", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) { printf("open failed %lu\n", GetLastError()); return 1; }
    WinHttpSetTimeouts(s, 50, 50, 50, 50);
    int v = 0; DWORD sz = sizeof(v);
    if (WinHttpQueryOption(s, WINHTTP_OPTION_CONNECT_TIMEOUT, &v, &sz)) printf("connect = %d\n", v);
    v = 0; sz = sizeof(v);
    if (WinHttpQueryOption(s, WINHTTP_OPTION_SEND_TIMEOUT, &v, &sz)) printf("send    = %d\n", v);
    v = 0; sz = sizeof(v);
    if (WinHttpQueryOption(s, WINHTTP_OPTION_RECEIVE_TIMEOUT, &v, &sz)) printf("recv    = %d\n", v);
    v = 0; sz = sizeof(v);
    if (WinHttpQueryOption(s, WINHTTP_OPTION_RESOLVE_TIMEOUT, &v, &sz)) printf("resolve = %d\n", v);
    return 0;
}
