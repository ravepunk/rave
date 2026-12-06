#include <cstdio>
#include <cwchar>
#include <windows.h>
#include <tlhelp32.h>
int main() {
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W e{}; e.dwSize = sizeof(e);
    BOOL ok = Process32FirstW(s, &e);
    int n = 0;
    while (ok && n < 40) {
        wprintf(L"%3d pid=%-6lu [%s]\n", n, e.th32ProcessID, e.szExeFile);
        ok = Process32NextW(s, &e); n++;
    }
    printf("total=%d lastGle=%lu\n", n, GetLastError());
    return 0;
}
