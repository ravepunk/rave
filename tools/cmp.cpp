#include <cstdio>
#include <windows.h>
#include <tlhelp32.h>
int main() {
    // Compare snapshot scoping: SNAPALL vs SNAPPROCESS
    for (int mode = 0; mode < 2; ++mode) {
        DWORD flags = mode == 0 ? TH32CS_SNAPPROCESS : (TH32CS_SNAPALL);
        HANDLE s = CreateToolhelp32Snapshot(flags, 0);
        PROCESSENTRY32W e{}; e.dwSize = sizeof(e);
        BOOL ok = Process32FirstW(s, &e);
        int n=0, hits=0;
        while (ok) { n++; if (e.szExeFile[0]=='R') hits++; ok = Process32NextW(s,&e); }
        printf("flags=0x%lX seen=%d R=%d\n", flags, n, hits);
        CloseHandle(s);
    }
    // Try the explorer-session trick: snapshot of session 0 vs own
    DWORD mySess=0; ProcessIdToSessionId(GetCurrentProcessId(), &mySess);
    printf("my session=%lu\n", mySess);
    return 0;
}
