#include <cstdio>
#include <windows.h>
#include <tlhelp32.h>
int main() {
    DWORD sid = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &sid);
    printf("probe pid=%lu session=%lu\n", GetCurrentProcessId(), sid);
    HANDLE rs = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W e{}; e.dwSize = sizeof(e);
    BOOL ok = Process32FirstW(rs, &e);
    int n=0; while (ok) { n++; ok = Process32NextW(rs,&e); }
    printf("snapshot sees %d\n", n);
    DWORD ls = 0;
    ProcessIdToSessionId(5068, &ls);
    printf("roblox 5068 session=%lu\n", ls);
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, 5068);
    printf("OpenProcess QUERY_LIMITED on 5068 = %p gle=%lu\n", h, GetLastError());
    return 0;
}
