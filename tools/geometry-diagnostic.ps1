Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class GeometryRead {
 [DllImport("kernel32.dll", SetLastError=true)] public static extern IntPtr OpenProcess(uint access, bool inherit, uint pid);
 [DllImport("kernel32.dll", SetLastError=true)] static extern bool ReadProcessMemory(IntPtr handle, IntPtr address, byte[] buffer, UIntPtr size, out UIntPtr read);
 [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr handle);
 public static byte[] Read(IntPtr handle, long address, int size) {
  var data=new byte[size]; UIntPtr read;
  if(!ReadProcessMemory(handle,new IntPtr(address),data,(UIntPtr)size,out read) || read.ToUInt64()!=(ulong)size)
    throw new Exception("Read 0x"+address.ToString("X")+" failed: "+Marshal.GetLastWin32Error());
  return data;
 }
 public static long Pointer(IntPtr h,long a) {return BitConverter.ToInt64(Read(h,a,8),0);}
}
"@
$target = Get-Process RobloxPlayerBeta -ErrorAction Stop | Select-Object -First 1
$processHandle = [GeometryRead]::OpenProcess(0x410,$false,$target.Id)
if ($processHandle -eq [IntPtr]::Zero) {throw "OpenProcess failed: $([Runtime.InteropServices.Marshal]::GetLastWin32Error())"}
try {
 $baseAddress=$target.MainModule.BaseAddress.ToInt64()
 $engine=[GeometryRead]::Pointer($processHandle,$baseAddress+0x8a07518)
 $fake=[GeometryRead]::Pointer($processHandle,$engine+0xaf0)
 $model=[GeometryRead]::Pointer($processHandle,$fake+0x1f8)
 $workspaceAddress=[GeometryRead]::Pointer($processHandle,$model+0x168)
 $world=[GeometryRead]::Pointer($processHandle,$workspaceAddress+0x408)
 'pid={0} base=0x{1:X} model=0x{2:X} workspace=0x{3:X} world=0x{4:X}' -f $target.Id,$baseAddress,$model,$workspaceAddress,$world
 $data=[GeometryRead]::Read($processHandle,$world+0x298,128)
 for ($index=0;$index -lt 16;$index++) {'World+0x{0:X}: 0x{1:X}' -f (0x298+8*$index),[BitConverter]::ToInt64($data,8*$index)}
 $begin=[BitConverter]::ToInt64($data,0)
 $end=[BitConverter]::ToInt64($data,8)
 $capacity=[BitConverter]::ToInt64($data,16)
 'range bytes={0} capacity_bytes={1}' -f ($end-$begin),($capacity-$begin)
 $slots=[GeometryRead]::Read($processHandle,$begin,[int]($end-$begin))
 $valid=0; $collidable=0
 for ($index=0;$index -lt ($slots.Length/8);$index++) {
  $primitive=[BitConverter]::ToInt64($slots,8*$index)
  try {
   $part=[GeometryRead]::Read($processHandle,$primitive+0xb0,0x120)
   $x=[BitConverter]::ToSingle($part,0x114);$y=[BitConverter]::ToSingle($part,0x118);$z=[BitConverter]::ToSingle($part,0x11c)
   if ($x -gt 0 -and $y -gt 0 -and $z -gt 0 -and $x -lt 10000 -and $y -lt 10000 -and $z -lt 10000) {
    $valid++
    if ($part[0x10e] -band 8) {$collidable++}
    if ($valid -le 5) {'primitive=0x{0:X} size=({1},{2},{3}) flags=0x{4:X}' -f $primitive,$x,$y,$z,$part[0x10e]}
   }
  } catch {}
 }
 'slots={0} valid={1} collidable={2}' -f ($slots.Length/8),$valid,$collidable
} finally {[void][GeometryRead]::CloseHandle($processHandle)}

