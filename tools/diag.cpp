#include <cstdio>
#include <cstdlib>
#include <cerrno>
#include <cwchar>
#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>

int main(int argc, char** argv) {
    DWORD requested = 0;
    if (argc > 2) {
        std::fprintf(stderr, "usage: diag.exe [PID]\n");
        return 2;
    }
    if (argc == 2) {
        char* end = nullptr;
        errno = 0;
        const unsigned long value = std::strtoul(argv[1], &end, 10);
        if (errno || !end || end == argv[1] || *end || !value || argv[1][0] == '-') {
            std::fprintf(stderr, "invalid PID\n");
            return 2;
        }
        requested = static_cast<DWORD>(value);
    }
    DWORD session = 0;
    const BOOL session_ok = ProcessIdToSessionId(GetCurrentProcessId(), &session);
    std::printf("self_pid=%lu pointer_bits=%zu session_ok=%d session=%lu entry_size=%zu\n",
        GetCurrentProcessId(), sizeof(void*) * 8, session_ok, session, sizeof(PROCESSENTRY32W));
    wchar_t path[32768]{};
    if (GetModuleFileNameW(nullptr, path, 32768))
        std::printf("binary=%ls\n", path);

    DWORD found = 0;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        std::printf("snapshot failed error=%lu\n", error);
    } else {
        PROCESSENTRY32W entry{};
        entry.dwSize = sizeof(entry);
        BOOL ok = Process32FirstW(snapshot, &entry);
        unsigned count = 0;
        while (ok) {
            ++count;
            if (_wcsicmp(entry.szExeFile, L"RobloxPlayerBeta.exe") == 0) {
                found = entry.th32ProcessID;
                std::printf("match pid=%lu name=%ls\n", found, entry.szExeFile);
            }
            ok = Process32NextW(snapshot, &entry);
        }
        const DWORD error = GetLastError();
        std::printf("scanned=%u end_error=%lu normal_end=%s\n", count, error,
            error == ERROR_NO_MORE_FILES ? "yes" : "no");
        CloseHandle(snapshot);
    }

    const DWORD pid = requested ? requested : found;
    if (!pid) {
        std::printf("target not found; pass a current PID to test access independently\n");
        return 1;
    }
    HANDLE process = OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, FALSE, pid);
    if (!process) {
        const DWORD error = GetLastError();
        std::printf("OpenProcess pid=%lu failed error=%lu\n", pid, error);
        return 1;
    }
    std::printf("OpenProcess pid=%lu succeeded\n", pid);
    DWORD path_length = 32768;
    if (QueryFullProcessImageNameW(process, 0, path, &path_length))
        std::printf("target_image=%ls\n", path);
    else
        std::printf("QueryFullProcessImageName failed error=%lu\n", GetLastError());

    HMODULE modules[1]{};
    DWORD needed = 0;
    if (!EnumProcessModules(process, modules, sizeof(modules), &needed)) {
        const DWORD error = GetLastError();
        std::printf("EnumProcessModules failed error=%lu\n", error);
        CloseHandle(process);
        return 1;
    }
    if (needed < sizeof(HMODULE) || !modules[0]) {
        std::printf("EnumProcessModules returned no image\n");
        CloseHandle(process);
        return 1;
    }
    std::printf("image_base=%p module_bytes=%lu\n", static_cast<void*>(modules[0]), needed);
    IMAGE_DOS_HEADER dos{};
    SIZE_T read = 0;
    const BOOL read_ok = ReadProcessMemory(process, modules[0], &dos, sizeof(dos), &read);
    const DWORD read_error = read_ok ? ERROR_SUCCESS : GetLastError();
    std::printf("read_ok=%d bytes=%zu error=%lu dos_magic=0x%X\n", read_ok, read, read_error, dos.e_magic);
    CloseHandle(process);
    return read_ok && read == sizeof(dos) && dos.e_magic == IMAGE_DOS_SIGNATURE ? 0 : 1;
}
