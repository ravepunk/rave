; Syscall stub templates.
;
; The stubs are emitted byte-for-byte with `db`. MASM x64 rejects every
; `rip`-qualified form (A2006 undefined symbol: rip) and the label-based
; `[ $ + n ]` form assembles but depends on assembler-specific offset
; arithmetic. Raw bytes remove both problems: the encoding below is exactly
; what the CPU executes, and native_api.cpp patches it at known offsets.
;
; Per-stub layout, 32 bytes:
;
;   +0   4C 8B D1              mov r10, rcx
;   +3   B8 xx xx xx xx        mov eax, ssn        <- immediate patched at +4
;   +8   FF 25 00 00 00 00     jmp qword [rip+0]   <- disp32 patched at +10
;   +14  48 8B 05 00 00 00 00  mov rax, [rip+0]    <- disp32 patched at +17
;   +21  FF E0                 jmp rax
;   +23  CC CC CC CC CC CC CC CC CC              padding to 32
;
; Two exit paths are prepared because the target may or may not be reachable by
; a 32-bit RIP-relative displacement:
;
;   primary  `jmp [rip+0]` with the disp32 rewritten to point at an 8-byte slot
;            holding the address of ntdll's `syscall` instruction. One
;            instruction, no register clobber.
;   fallback `mov rax, [rip+0]; jmp rax`, same disp32 trick against a slot
;            holding the full 64-bit target. Used when the primary path cannot
;            reach, which native_api.cpp decides at patch time.
;
; The `mov eax, 0` placeholder is never executed as zero: native_api.cpp writes
; the resolved syscall number into it before any stub is called. Nothing in the
; shipped image encodes a syscall number.

.CODE

PUBLIC stub_read_virtual_mem
stub_read_virtual_mem PROC
    db 4Ch, 8Bh, 0D1h
    db 0B8h, 00h, 00h, 00h, 00h
    db 0FFh, 25h, 00h, 00h, 00h, 00h
    db 48h, 8Bh, 05h, 00h, 00h, 00h, 00h
    db 0FFh, 0E0h
    db 0CCh, 0CCh, 0CCh, 0CCh, 0CCh, 0CCh, 0CCh, 0CCh, 0CCh
stub_read_virtual_mem ENDP

PUBLIC stub_write_virtual_mem
stub_write_virtual_mem PROC
    db 4Ch, 8Bh, 0D1h
    db 0B8h, 00h, 00h, 00h, 00h
    db 0FFh, 25h, 00h, 00h, 00h, 00h
    db 48h, 8Bh, 05h, 00h, 00h, 00h, 00h
    db 0FFh, 0E0h
    db 0CCh, 0CCh, 0CCh, 0CCh, 0CCh, 0CCh, 0CCh, 0CCh, 0CCh
stub_write_virtual_mem ENDP

PUBLIC stub_alloc_virtual_mem
stub_alloc_virtual_mem PROC
    db 4Ch, 8Bh, 0D1h
    db 0B8h, 00h, 00h, 00h, 00h
    db 0FFh, 25h, 00h, 00h, 00h, 00h
    db 48h, 8Bh, 05h, 00h, 00h, 00h, 00h
    db 0FFh, 0E0h
    db 0CCh, 0CCh, 0CCh, 0CCh, 0CCh, 0CCh, 0CCh, 0CCh, 0CCh
stub_alloc_virtual_mem ENDP

PUBLIC stub_protect_virtual_mem
stub_protect_virtual_mem PROC
    db 4Ch, 8Bh, 0D1h
    db 0B8h, 00h, 00h, 00h, 00h
    db 0FFh, 25h, 00h, 00h, 00h, 00h
    db 48h, 8Bh, 05h, 00h, 00h, 00h, 00h
    db 0FFh, 0E0h
    db 0CCh, 0CCh, 0CCh, 0CCh, 0CCh, 0CCh, 0CCh, 0CCh, 0CCh
stub_protect_virtual_mem ENDP

PUBLIC stub_query_virtual_mem
stub_query_virtual_mem PROC
    db 4Ch, 8Bh, 0D1h
    db 0B8h, 00h, 00h, 00h, 00h
    db 0FFh, 25h, 00h, 00h, 00h, 00h
    db 48h, 8Bh, 05h, 00h, 00h, 00h, 00h
    db 0FFh, 0E0h
    db 0CCh, 0CCh, 0CCh, 0CCh, 0CCh, 0CCh, 0CCh, 0CCh, 0CCh
stub_query_virtual_mem ENDP

END
