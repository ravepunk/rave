# Attach diagnostic — 2026-12-06

## Implemented
- Retry attach when the same PID previously failed to produce a valid handle/base.
- Keep explicit wide Toolhelp APIs; remove the unverified charset/truncated-enumeration explanation.
- Repair diag.cpp with psapi.h, runtime PID input, enumeration termination diagnostics, image identity, actual module base, checked read size, and handle cleanup.
- Report Win32 errors on failure only; remove stale PID and image-address assumptions.

## Verified in this execution context
- Release x64 application build succeeded.
- Diagnostic compiled with MSVC /W4 without warnings.
- PROCESSENTRY32W size: 568; pointer width: 64; session: 5.
- Toolhelp: 35 entries, termination ERROR_NO_MORE_FILES (18).
- PowerShell Get-Process found RobloxPlayerBeta PID 5068.
- diag.exe 5068: OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION) failed with ERROR_ACCESS_DENIED (5).
- Module enumeration and memory read were not reached.

This establishes a difference in process visibility and an access failure for this executable/context. It does not establish the cause, or validate visibility geometry. The earlier successful OpenProcess result has not been reproduced here.

## Reproduce
Run the same tools/diag.exe with a freshly confirmed PID in the context being compared:

    .\tools\diag.exe <PID>
    Get-FileHash .\tools\diag.exe -Algorithm SHA256

Diagnostic SHA256: 9DD7DAFB59D6D5C20062154D2AD5A690B4B66EF18639616524F1C0A4C732B7D1
Release rave.exe SHA256: C720878BB34D7BF257F6DD85801536C87CCE265218C7DDD045D7D6A345EB61A2

No installed/elevated executable was replaced. No offsets were changed. No alternative enumeration method was added because it would not resolve the observed access denial.

## Visibility follow-up — live container layout

Read-only inspection of the running client confirmed that World+0x298 holds a begin/end/capacity vector header. It is not an inline 8192-pointer array. A captured pass contained 497 readable primitives, 295 with the collision flag set (before the production size filters).

The production collector now validates the header and reads pointers from [begin,end), using the generated World/Primitives offsets. The Visual menu displays last_stage() when geometry is empty instead of always saying it is waiting for the first pass.

Regression test: tools/visibility-regression.cpp exercises the actual production collector using local fixtures, plus blocked/clear/ignored rays, collision filtering, deduplication and malformed/oversized/empty containers. Compiled /W4 and passed. Release x64 build succeeded. Installed rave.exe and launcher via install-shortcut.ps1 with source/destination SHA256 verification; desktop rave.lnk refreshed. Installed rave.exe SHA256 prefix: 715A486AD414D890. The game's final visual behavior still requires reopening the updated overlay; no successful live overlay run is claimed by these tests.
