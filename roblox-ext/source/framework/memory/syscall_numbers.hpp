#ifndef syscall_numbers_hpp
#define syscall_numbers_hpp

#include <cstdint>

// The MASM stubs in syscalls.asm are templates with placeholder immediates. They
// are copied into a private read/execute page at startup and patched in place by
// native_api::resolve(), so nothing here is a variable the stubs read: these
// declarations only give the C++ side the addresses of the templates to copy.
//
// The stub encoding is fixed and 32 bytes long, emitted with `db` in the .asm
// because masm x64 rejects `rip`-qualified operands. Offsets within a stub:
//
//   +0   4C 8B D1              mov r10, rcx
//   +3   B8 xx xx xx xx        mov eax, ssn          -> patch u32 at +4
//   +8   FF 25 00 00 00 00     jmp qword [rip+0]     -> patch i32 at +10
//   +14  48 8B 05 00 00 00 00  mov rax, [rip+0]      -> patch i32 at +17
//   +21  FF E0                 jmp rax
//   +23  CC x9                 padding
//
// sizeof(stub) is 32; this is asserted in native_api.cpp against the linker's
// own spacing between the consecutive stubs.

extern "C"
{
    void stub_read_virtual_mem( );
    void stub_write_virtual_mem( );
    void stub_alloc_virtual_mem( );
    void stub_protect_virtual_mem( );
    void stub_query_virtual_mem( );
}

namespace syscall_stub
{
    constexpr std::size_t size = 32;

    constexpr std::size_t offset_ssn = 4;         // u32 immediate of `mov eax, imm32`
    constexpr std::size_t offset_jmp_disp = 10;   // i32 displacement of `jmp [rip+disp]`
    constexpr std::size_t offset_mov_disp = 17;   // i32 displacement of `mov rax, [rip+disp]`
}  // namespace syscall_stub

#endif  // syscall_numbers_hpp
