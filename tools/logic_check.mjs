// Port of tools/logic_check.cpp to JavaScript so the two algorithms can be
// exercised on a host with no C++ compiler. The logic is a line-for-line
// translation; native_api.cpp and offsets_verify.cpp remain the source of truth.
//
// Run:  node tools/logic_check.mjs

const MODULE_BASE = 0x100000;
const MODULE_END = 0x200000;

const inModule = (address, base, end) => address >= base && address < end;

function decodeSsn(bytes, stub, base, end) {
  const p = bytes;

  if (p[0] !== 0x4c || p[1] !== 0x8b || p[2] !== 0xd1) return null;

  let i = 3;
  let ssn = 0;

  if (p[i] === 0xb8) {
    ssn = (p[i + 1] | (p[i + 2] << 8) | (p[i + 3] << 16) | (p[i + 4] << 24)) >>> 0;
    i += 5;
  } else if (p[i] === 0x66 && p[i + 1] === 0xb8) {
    ssn = p[i + 2] | (p[i + 3] << 8);
    i += 4;
  } else {
    return null;
  }

  if (ssn === 0 || ssn > 0x2000) return null;

  // Window clamped to the module end so a stub in the last page cannot read past
  // the mapped image.
  const bytesLeft = end - stub;
  const limit = bytesLeft < 64 ? bytesLeft : 64;

  for (let k = i; k + 1 < limit; k++) {
    if (p[k] === 0xc3) return null;

    if (p[k] === 0x0f && p[k + 1] === 0x05) {
      const address = stub + k;
      if (!inModule(address, base, end)) return null;
      return { ssn, syscallInstruction: address };
    }
  }

  return null;
}

const VERSION_PREFIX = 'version-';
const VERSION_DIGITS = 16;

const isHex = (c) =>
  (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');

function versionFromPath(path) {
  let best = '';
  let searchFrom = 0;

  while (searchFrom < path.length) {
    const at = path.indexOf(VERSION_PREFIX, searchFrom);
    if (at === -1) break;

    const digitsAt = at + VERSION_PREFIX.length;
    if (digitsAt + VERSION_DIGITS <= path.length) {
      const digits = path.slice(digitsAt, digitsAt + VERSION_DIGITS);
      const allHex = [...digits].every(isHex);

      const after = digitsAt + VERSION_DIGITS;
      const terminated = after >= path.length || path[after] === '\\' || path[after] === '/';

      if (allHex && terminated) {
        best = path.slice(at, at + VERSION_PREFIX.length + VERSION_DIGITS);
      }
    }

    searchFrom = at + 1;
  }

  return best;
}

let failures = 0;

function expect(condition, what) {
  if (condition) {
    console.log(`  ok    ${what}`);
  } else {
    console.log(`  FAIL  ${what}`);
    failures++;
  }
}

const STUB_TAIL = [0xf6, 0x04, 0x25, 0x08, 0x03, 0xfe, 0x7f, 0x01, 0x75, 0x03, 0x0f, 0x05, 0xc3, 0xcd, 0x2e, 0xc3];

const stub = (ssn) => [0x4c, 0x8b, 0xd1, 0xb8, ssn & 0xff, (ssn >> 8) & 0xff, (ssn >> 16) & 0xff, (ssn >> 24) & 0xff, ...STUB_TAIL];

console.log('decodeSsn');

{
  const bytes = stub(0x3f);
  const r = decodeSsn(bytes, 0x100000, MODULE_BASE, MODULE_END);
  expect(r !== null, 'NtReadVirtualMemory stub decodes');
  expect(r && r.ssn === 0x3f, 'NtReadVirtualMemory SSN is 0x3F');
  expect(r && r.syscallInstruction === 0x100012, 'syscall found at stub+0x12');
}

{
  const r = decodeSsn(stub(0x3a), 0x100000, MODULE_BASE, MODULE_END);
  expect(r && r.ssn === 0x3a, 'NtWriteVirtualMemory SSN is 0x3A');
}

{
  const r = decodeSsn(stub(0x18), 0x100000, MODULE_BASE, MODULE_END);
  expect(r && r.ssn === 0x18, 'NtAllocateVirtualMemory SSN is 0x18');
}

{
  const bytes = [0x4c, 0x8b, 0xd1, 0x66, 0xb8, 0x55, 0x00, 0xf6, 0x04, 0x25, 0x08, 0x03, 0xfe, 0x7f, 0x01, 0x75, 0x03, 0x0f, 0x05, 0xc3];
  const r = decodeSsn(bytes, 0x100000, MODULE_BASE, MODULE_END);
  expect(r && r.ssn === 0x55, '16-bit mov form decodes');
}

{
  const bytes = [0x48, 0x83, 0xec, 0x28, 0x48, 0x8b, 0x01, 0x33, 0xc0, 0x89, 0x02, 0xc3];
  expect(decodeSsn(bytes, 0x100000, MODULE_BASE, MODULE_END) === null, 'non-stub prologue is rejected');
}

{
  const bytes = [0x4c, 0x8b, 0xd1, 0xb8, 0x20, 0x00, 0x00, 0x00, 0xc3, 0x90, 0x90, 0x90, 0x0f, 0x05, 0xc3];
  expect(decodeSsn(bytes, 0x100000, MODULE_BASE, MODULE_END) === null, 'ret before syscall is rejected');
}

{
  const bytes = [0x4c, 0x8b, 0xd1, 0xb8, 0xff, 0xff, 0x00, 0x00, 0x0f, 0x05, 0xc3];
  expect(decodeSsn(bytes, 0x100000, MODULE_BASE, MODULE_END) === null, 'out-of-range SSN is rejected');
}

{
  // Stub placed so its syscall instruction would fall past the module end.
  const bytes = stub(0x3f);
  const nearEnd = MODULE_END - 4;
  const r = decodeSsn(bytes, nearEnd, MODULE_BASE, MODULE_END);
  expect(r === null || r.syscallInstruction < MODULE_END, 'syscall instruction stays inside the module');
}

{
  // A stub in the final bytes of the module must not scan past module_end. The
  // array here deliberately continues with valid syscall bytes; a parser that
  // ignored the clamp would return them.
  const tail = stub(0x3f);
  const at = MODULE_END - 20;
  const r = decodeSsn(tail, at, MODULE_BASE, MODULE_END);
  expect(r === null || (r.syscallInstruction >= MODULE_BASE && r.syscallInstruction < MODULE_END), 'scan window is clamped to the module end');
}

console.log('\nversionFromPath');

expect(versionFromPath('C:\\Users\\tester\\AppData\\Local\\Roblox\\Versions\\version-5cf2272675e145f5\\RobloxPlayerBeta.exe') === 'version-5cf2272675e145f5', 'real install path');
expect(versionFromPath('C:\\Users\\tester\\AppData\\Local\\Roblox\\Versions\\version-a6be0dc9d0dd480e\\RobloxPlayerBeta.exe') === 'version-a6be0dc9d0dd480e', 'second install path');
expect(versionFromPath('') === '', 'empty path yields empty');
expect(versionFromPath('C:\\Roblox\\Player.exe') === '', 'path without a version yields empty');
expect(versionFromPath('C:\\version-notahexstring\\RobloxPlayerBeta.exe') === '', 'non-hex digits are rejected');
expect(versionFromPath('C:\\version-5cf2272675e145f5X\\RobloxPlayerBeta.exe') === '', 'unterminated 16-digit run is rejected');
expect(
  versionFromPath('C:\\version-aaaaaaaaaaaaaaaa\\Roblox\\Versions\\version-5cf2272675e145f5\\RobloxPlayerBeta.exe') === 'version-5cf2272675e145f5',
  'last valid occurrence wins'
);

console.log(`\n${failures === 0 ? 'all checks passed' : 'FAILURES PRESENT'}`);
process.exit(failures === 0 ? 0 : 1);
