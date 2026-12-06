#include <cstdio>
#include <windows.h>
#include <tlhelp32.h>
int main() {
    printf("sizeof(PROCESSENTRY32A)=%zu\n", sizeof(PROCESSENTRY32A));
    printf("sizeof(PROCESSENTRY32W)=%zu\n", sizeof(PROCESSENTRY32W));
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    printf("snap=%p gle=%lu\n", s, GetLastError());
    if (s == INVALID_HANDLE_VALUE) return 1;
    PROCESSENTRY32 e{}; e.dwSize = sizeof(e);
    BOOL ok = Process32First(s, &e);
    printf("first=%d gle=%lu dwSize=%lu\n", ok, GetLastError(), e.dwSize);
    int n = 0, hits = 0;
    while (ok) {
        if (e.szExeFile[0]=='R') { printf("  R: pid=%lu [%s]\n", e.th32ProcessID, e.szExeFile); hits++; }
        ok = Process32Next(s, &e); n++;
    }
    printf("scanned=%d R-hits=%d\n", n, hits);
    return 0;
}
