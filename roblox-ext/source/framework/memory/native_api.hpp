#ifndef native_api_hpp
#define native_api_hpp

#include <Windows.h>

#include <cstddef>
#include <cstdint>

// Resolves the Zw* export for each syscall, extracts its SSN from ntdll's own
// stub, then builds a private executable trampoline per call:
//
//   mov r10, rcx        ; required by the syscall ABI
//   mov eax, <ssn>      ; patched with the resolved number
//   jmp [rip+disp]      ; disp points at an 8-byte slot holding ntdll's `syscall`
//                       ; instruction address, so the syscall executes inside
//                       ; ntdll rather than in this module
//
// All trampolines live in one VirtualAlloc'd PAGE_EXECUTE_READWRITE region
// allocated near ntdll, which keeps the RIP-relative displacement inside 2 GB.
// If the allocation cannot be placed nearby, the `mov rax, [rip+disp]; jmp rax`
// path is used instead, which reaches the full 64-bit range.
namespace native_api
{
    enum class call_id : int
    {
        read_virtual_memory = 0,
        write_virtual_memory,
        alloc_virtual_memory,
        protect_virtual_memory,
        query_virtual_memory,
        count
    };

    struct call_t
    {
        const char* ntdll_export;
        std::uint32_t ssn;
        std::uint64_t syscall_instruction;
        std::uint64_t ntdll_stub;
        std::uint64_t trampoline;
        bool resolved;
        bool direct;   // true when the `jmp [rip+disp]` path is in use
    };

    // Builds the trampolines and returns the number of resolved calls. Safe to
    // call more than once; the previous region is released first.
    std::uint32_t resolve( ) noexcept;

    [[nodiscard]] const call_t& info( call_id id ) noexcept;

    // One char per call: '.' unresolved, 'R' resolved from the stub bytes,
    // 'H' resolved through the export address after the stub could not be
    // decoded. A trailing '!' marks a call whose trampoline used the far path.
    [[nodiscard]] const char* status_string( ) noexcept;

    [[nodiscard]] bool ready( ) noexcept;

    // Base and size of the executable region holding the trampolines.
    [[nodiscard]] std::uint64_t trampoline_base( ) noexcept;
    [[nodiscard]] std::size_t trampoline_size( ) noexcept;
}  // namespace native_api

// The entry points the rest of the code calls. These are ordinary function
// pointers into the trampoline region, not the MASM templates.
extern "C"
{
    extern long ( *nt_read_virtual_mem )( HANDLE, PVOID, PVOID, SIZE_T, PSIZE_T );
    extern long ( *nt_write_virtual_mem )( HANDLE, PVOID, PVOID, SIZE_T, PSIZE_T );
    extern long ( *nt_alloc_virtual_mem )( HANDLE, PVOID, PSIZE_T, ULONG, ULONG );
}

#endif  // native_api_hpp
