#include <cstdio>
#include <cwchar>
#include <windows.h>
#include <tlhelp32.h>
int main() {
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    printf("snap=%p gle=%lu\n", s, GetLastError());
    if (s == INVALID_HANDLE_VALUE) return 1;
    PROCESSENTRY32W e{}; e.dwSize = sizeof(e);
    printf("dwSize=%lu sizeof=%zu\n", e.dwSize, sizeof(e));
    BOOL ok = Process32FirstW(s, &e);
    printf("first=%d gle=%lu\n", ok, GetLastError());
    int n = 0, hits = 0;
    while (ok) {
        if (e.szExeFile[0]=='R') { wprintf(L"  R: pid=%lu [%s]\n", e.th32ProcessID, e.szExeFile); hits++; }
        ok = Process32NextW(s, &e); n++;
    }
    printf("scanned=%d R-hits=%d\n", n, hits);
    return 0;
}
