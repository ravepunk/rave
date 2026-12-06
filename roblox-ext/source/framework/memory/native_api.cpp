#include "native_api.hpp"

#include <array>
#include <cstring>

#include <framework/memory/syscall_numbers.hpp>

namespace
{
    constexpr std::size_t call_count = static_cast< std::size_t >( native_api::call_id::count );

    // Order must match call_id.
    constexpr const char* export_names[ call_count ] = {
        "NtReadVirtualMemory",
        "NtWriteVirtualMemory",
        "NtAllocateVirtualMemory",
        "NtProtectVirtualMemory",
        "NtQueryVirtualMemory",
    };

    // The template bodies assembled into the image. Each is 32 bytes.
    using stub_fn = void ( * )( );
    constexpr stub_fn stub_templates[ call_count ] = {
        &stub_read_virtual_mem,
        &stub_write_virtual_mem,
        &stub_alloc_virtual_mem,
        &stub_protect_virtual_mem,
        &stub_query_virtual_mem,
    };

    constexpr const char* anchor_export = "NtClose";

    std::array< native_api::call_t, call_count > g_calls{};
    std::array< char, call_count + 1 > g_status{};
    bool g_ready = false;

    std::uint64_t g_region_base = 0;
    std::size_t g_region_size = 0;

    [[nodiscard]] bool in_module( std::uint64_t address, std::uint64_t base, std::uint64_t end ) noexcept
    {
        return address >= base && address < end;
    }

    // For a 64-bit PE the exception directory holds IMAGE_RUNTIME_FUNCTION_ENTRY
    // records (BeginAddress/EndAddress/UnwindData, 12 bytes each) covering every
    // function with unwind data. An export that lands outside every record is not
    // a real ntdll function, so its bytes must not be trusted as an SSN source.
    [[nodiscard]] bool covered_by_unwind( std::uint64_t module_base, std::uint64_t address ) noexcept
    {
        const auto* dos = reinterpret_cast< const IMAGE_DOS_HEADER* >( module_base );
        if ( dos->e_magic != IMAGE_DOS_SIGNATURE )
            return false;

        const auto* nt = reinterpret_cast< const IMAGE_NT_HEADERS* >( module_base + dos->e_lfanew );
        if ( nt->Signature != IMAGE_NT_SIGNATURE )
            return false;

        const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[ IMAGE_DIRECTORY_ENTRY_EXCEPTION ];
        if ( dir.VirtualAddress == 0 || dir.Size == 0 )
            return false;

        const auto* first = reinterpret_cast< const IMAGE_RUNTIME_FUNCTION_ENTRY* >( module_base + dir.VirtualAddress );
        const std::size_t count = dir.Size / sizeof( IMAGE_RUNTIME_FUNCTION_ENTRY );

        std::size_t lo = 0;
        std::size_t hi = count;
        while ( lo < hi )
        {
            const std::size_t mid = lo + ( hi - lo ) / 2;
            const auto& entry = first[ mid ];
            if ( address < module_base + entry.BeginAddress )
                hi = mid;
            else if ( address >= module_base + entry.EndAddress )
                lo = mid + 1;
            else
                return true;
        }

        return false;
    }

    // Reads the SSN out of a ntdll syscall stub:
    //   4C 8B D1              mov r10, rcx
    //   B8 xx xx xx xx        mov eax, imm32
    //   F6 04 25 08 03 FE 7F 01   test byte ptr [7FFE0308h], 1
    //   75 03                 jne +3
    //   0F 05                 syscall
    //   C3                    ret
    //   CD 2E                 int 2eh
    //   C3                    ret
    //
    // The 16-bit mov form (66 B8 xx xx) is handled too. The scan stops at the
    // first `ret` so it can never wander into the next function, and the window
    // is clamped to the module end so a stub in the final page cannot read past
    // the mapped image.
    [[nodiscard]] bool decode_ssn(
        std::uint64_t stub,
        std::uint64_t module_base,
        std::uint64_t module_end,
        std::uint32_t& ssn_out,
        std::uint64_t& syscall_out ) noexcept
    {
        const auto* p = reinterpret_cast< const std::uint8_t* >( stub );

        if ( p[ 0 ] != 0x4C || p[ 1 ] != 0x8B || p[ 2 ] != 0xD1 )
            return false;

        std::size_t i = 3;
        std::uint32_t ssn = 0;

        if ( p[ i ] == 0xB8 )
        {
            std::memcpy( &ssn, p + i + 1, sizeof( ssn ) );
            i += 5;
        }
        else if ( p[ i ] == 0x66 && p[ i + 1 ] == 0xB8 )
        {
            std::uint16_t narrow = 0;
            std::memcpy( &narrow, p + i + 2, sizeof( narrow ) );
            ssn = narrow;
            i += 4;
        }
        else
        {
            return false;
        }

        if ( ssn == 0 || ssn > 0x2000 )
            return false;

        const std::size_t bytes_left = static_cast< std::size_t >( module_end - stub );
        const std::size_t limit = bytes_left < 64 ? bytes_left : 64;

        for ( std::size_t k = i; k + 1 < limit; ++k )
        {
            const std::uint8_t byte = p[ k ];

            if ( byte == 0xC3 )
                return false;

            if ( byte == 0x0F && p[ k + 1 ] == 0x05 )
            {
                const std::uint64_t address = stub + k;
                if ( !in_module( address, module_base, module_end ) )
                    return false;

                ssn_out = ssn;
                syscall_out = address;
                return true;
            }
        }

        return false;
    }

    // Allocates the trampoline region as close to ntdll as possible. A
    // RIP-relative jump reaches +/-2 GB, so proximity keeps the single-instruction
    // exit path usable; the caller falls back to the `mov rax, [rip+disp]; jmp rax`
    // form otherwise.
    [[nodiscard]] bool allocate_region( std::uint64_t ntdll_base, std::size_t size, std::uint64_t& base_out )
    {
        SYSTEM_INFO info{};
        GetSystemInfo( &info );

        const std::uint64_t granularity = info.dwAllocationGranularity ? info.dwAllocationGranularity : 0x10000;
        const std::uint64_t span = 0x40000000ull;  // 1 GB, well inside the 2 GB reach

        // Probe downward and upward from ntdll in allocation-granularity steps.
        for ( std::uint64_t delta = granularity; delta < span; delta += granularity )
        {
            for ( int direction = 0; direction < 2; ++direction )
            {
                const std::uint64_t candidate =
                    direction == 0 ? ( ntdll_base - delta ) : ( ntdll_base + delta );

                if ( candidate < granularity )
                    continue;

                void* block = VirtualAlloc(
                    reinterpret_cast< void* >( candidate ),
                    size,
                    MEM_RESERVE | MEM_COMMIT,
                    PAGE_EXECUTE_READWRITE );

                if ( block )
                {
                    base_out = reinterpret_cast< std::uint64_t >( block );
                    return true;
                }
            }
        }

        // Last resort: let the allocator choose. The far exit path covers it.
        void* block = VirtualAlloc( nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE );
        if ( !block )
            return false;

        base_out = reinterpret_cast< std::uint64_t >( block );
        return true;
    }

    void write_u32( std::uint64_t at, std::uint32_t value ) noexcept
    {
        std::memcpy( reinterpret_cast< void* >( at ), &value, sizeof( value ) );
    }

    void write_i32( std::uint64_t at, std::int32_t value ) noexcept
    {
        std::memcpy( reinterpret_cast< void* >( at ), &value, sizeof( value ) );
    }

    void write_u64( std::uint64_t at, std::uint64_t value ) noexcept
    {
        std::memcpy( reinterpret_cast< void* >( at ), &value, sizeof( value ) );
    }

    // Difference between the end of a RIP-relative instruction and its target.
    // Returns false when the target is not encodable in 32 bits.
    [[nodiscard]] bool rip_delta( std::uint64_t instruction_end, std::uint64_t target, std::int32_t& out ) noexcept
    {
        const std::int64_t delta = static_cast< std::int64_t >( target ) - static_cast< std::int64_t >( instruction_end );
        if ( delta < INT32_MIN || delta > INT32_MAX )
            return false;

        out = static_cast< std::int32_t >( delta );
        return true;
    }
}  // namespace

// Definitions of the entry points declared in native_api.hpp. They start null
// and are repointed at the trampoline region by resolve().
extern "C"
{
    long ( *nt_read_virtual_mem )( HANDLE, PVOID, PVOID, SIZE_T, PSIZE_T ) = nullptr;
    long ( *nt_write_virtual_mem )( HANDLE, PVOID, PVOID, SIZE_T, PSIZE_T ) = nullptr;
    long ( *nt_alloc_virtual_mem )( HANDLE, PVOID, PSIZE_T, ULONG, ULONG ) = nullptr;
}

namespace native_api
{
    std::uint32_t resolve( ) noexcept    {
        g_ready = false;
        g_status.fill( '.' );
        g_status[ call_count ] = '\0';

        // Release any previous region so a re-resolve does not leak.
        if ( g_region_base )
        {
            VirtualFree( reinterpret_cast< void* >( g_region_base ), 0, MEM_RELEASE );
            g_region_base = 0;
            g_region_size = 0;
        }

        nt_read_virtual_mem = nullptr;
        nt_write_virtual_mem = nullptr;
        nt_alloc_virtual_mem = nullptr;

        const HMODULE ntdll = GetModuleHandleA( "ntdll.dll" );
        if ( !ntdll )
            return 0;

        const auto module_base = reinterpret_cast< std::uint64_t >( ntdll );

        const auto* dos = reinterpret_cast< const IMAGE_DOS_HEADER* >( module_base );
        if ( dos->e_magic != IMAGE_DOS_SIGNATURE )
            return 0;

        const auto* nt = reinterpret_cast< const IMAGE_NT_HEADERS* >( module_base + dos->e_lfanew );
        if ( nt->Signature != IMAGE_NT_SIGNATURE )
            return 0;

        const std::uint64_t module_end = module_base + nt->OptionalHeader.SizeOfImage;

        const auto anchor = reinterpret_cast< std::uint64_t >( GetProcAddress( ntdll, anchor_export ) );
        if ( !in_module( anchor, module_base, module_end ) )
            return 0;

        // Every export whose bytes are about to be read must itself be inside
        // ntdll and covered by unwind data. Otherwise the whole table is a decoy
        // and the SSNs would be attacker-controlled.
        for ( std::size_t i = 0; i < call_count; ++i )
        {
            const auto stub = reinterpret_cast< std::uint64_t >( GetProcAddress( ntdll, export_names[ i ] ) );
            if ( !stub || !in_module( stub, module_base, module_end ) )
                return 0;
            if ( !covered_by_unwind( module_base, stub ) )
                return 0;
        }

        // Reserve room for the stubs plus one 8-byte slot each for the targets
        // the RIP-relative displacements point at.
        const std::size_t code_size = call_count * syscall_stub::size;
        const std::size_t slot_size = call_count * sizeof( std::uint64_t );
        const std::size_t total = code_size + slot_size;

        if ( !allocate_region( module_base, total, g_region_base ) )
            return 0;

        g_region_size = total;

        std::uint32_t resolved = 0;

        for ( std::size_t i = 0; i < call_count; ++i )
        {
            call_t& call = g_calls[ i ];
            call.ntdll_export = export_names[ i ];
            call.ssn = 0;
            call.syscall_instruction = 0;
            call.ntdll_stub = 0;
            call.trampoline = 0;
            call.resolved = false;
            call.direct = false;

            const auto stub = reinterpret_cast< std::uint64_t >( GetProcAddress( ntdll, export_names[ i ] ) );
            if ( !stub )
                continue;

            call.ntdll_stub = stub;

            std::uint32_t ssn = 0;
            std::uint64_t syscall_instruction = 0;

            if ( decode_ssn( stub, module_base, module_end, ssn, syscall_instruction ) )
            {
                call.ssn = ssn;
                call.syscall_instruction = syscall_instruction;
                g_status[ i ] = 'R';
            }
            else
            {
                // The export itself begins with `mov r10, rcx; mov eax, imm32`,
                // and on modern builds the `syscall` lands before the int 2eh
                // compat path, so entering at the export address is correct even
                // when the immediate could not be decoded. The SSN stays 0 and
                // the trampoline keeps its placeholder, which is never reached
                // because the jump goes straight into ntdll.
                call.syscall_instruction = stub;
                g_status[ i ] = 'H';
            }

            // Copy the template into the executable region.
            const std::uint64_t trampoline = g_region_base + i * syscall_stub::size;
            std::memcpy( reinterpret_cast< void* >( trampoline ), reinterpret_cast< const void* >( stub_templates[ i ] ), syscall_stub::size );

            call.trampoline = trampoline;

            // Patch the SSN immediate. When decoding failed this stays 0; the
            // jump below never returns to it.
            write_u32( trampoline + syscall_stub::offset_ssn, call.ssn );

            // Optional pointer slot for the far exit path.
            const std::uint64_t slot = g_region_base + code_size + i * sizeof( std::uint64_t );
            write_u64( slot, call.syscall_instruction );

            // jmp qword [rip+disp] is at trampoline+8, six bytes long, so the
            // displacement is measured from trampoline+14.
            std::int32_t jmp_disp = 0;
            if ( rip_delta( trampoline + 14, slot, jmp_disp ) )
            {
                write_i32( trampoline + syscall_stub::offset_jmp_disp, jmp_disp );
                call.direct = true;
            }
            else
            {
                // Far path: mov rax, [rip+disp] at trampoline+14, seven bytes,
                // displacement measured from trampoline+21. The first exit
                // instruction is neutralised by pointing it at the same slot,
                // which is harmless because the mov/jmp pair below performs the
                // jump; redirecting it here keeps the bytes well defined.
                std::int32_t mov_disp = 0;
                if ( !rip_delta( trampoline + 21, slot, mov_disp ) )
                    continue;

                write_i32( trampoline + syscall_stub::offset_mov_disp, mov_disp );
                write_i32( trampoline + syscall_stub::offset_jmp_disp, mov_disp );
                g_status[ i ] = g_status[ i ] == 'R' ? 'r' : 'h';
            }

            call.resolved = true;
            ++resolved;
        }

        nt_read_virtual_mem = reinterpret_cast< decltype( nt_read_virtual_mem ) >(
            g_calls[ static_cast< std::size_t >( call_id::read_virtual_memory ) ].trampoline );
        nt_write_virtual_mem = reinterpret_cast< decltype( nt_write_virtual_mem ) >(
            g_calls[ static_cast< std::size_t >( call_id::write_virtual_memory ) ].trampoline );
        nt_alloc_virtual_mem = reinterpret_cast< decltype( nt_alloc_virtual_mem ) >(
            g_calls[ static_cast< std::size_t >( call_id::alloc_virtual_memory ) ].trampoline );

        g_ready = resolved == call_count &&
                  nt_read_virtual_mem != nullptr &&
                  nt_write_virtual_mem != nullptr &&
                  nt_alloc_virtual_mem != nullptr;

        return resolved;
    }

    const call_t& info( call_id id ) noexcept
    {
        std::size_t index = static_cast< std::size_t >( id );
        if ( index >= call_count )
            index = 0;
        return g_calls[ index ];
    }

    const char* status_string( ) noexcept
    {
        return g_status.data( );
    }

    bool ready( ) noexcept
    {
        return g_ready;
    }

    std::uint64_t trampoline_base( ) noexcept
    {
        return g_region_base;
    }

    std::size_t trampoline_size( ) noexcept
    {
        return g_region_size;
    }
}  // namespace native_api
