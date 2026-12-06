#include <cstdio>
#include <windows.h>
#include <tlhelp32.h>
int main() {
    printf("sizeof(PROCESSENTRY32)  = %zu\n", sizeof(PROCESSENTRY32));
    printf("sizeof(PROCESSENTRY32W) = %zu\n", sizeof(PROCESSENTRY32W));
    printf("UNICODE defined = %d\n",
#ifdef UNICODE
        1
#else
        0
#endif
    );
    printf("sizeof(PROCESSENTRY32.szExeFile) = %zu\n", sizeof(((PROCESSENTRY32*)0)->szExeFile));
    return 0;
}
