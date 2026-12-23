# build.ps1 - cross-compile a C program for a Samkoon HMI on the SigmaStar SSC020A
#             (ARMv7 Cortex-A7, armhf), e.g. the SK-102QS-G. See docs/toolchain.md.
#
# Uses SKTool 7.1's bundled musl hard-float toolchain (Marco\HMI4463), so nothing
# has to be downloaded. That toolchain is a Cygwin build, and two fixes are needed
# to run it from plain Windows:
#   1. Its libc headers live in tmp\include, not in the sysroot  -> -isystem
#   2. Its binutils `ld` is a 143-byte Cygwin symlink stub; collect2 spins forever
#      trying to resolve it                                       -> -fuse-ld=bfd
# The output is a STATIC binary, so it does not depend on the device's glibc 2.30.
# Mbed TLS is linked in only for a program with #define HK_TLS before hk.h (MQTT over TLS,
# docs/mqtt.md); its libraries come built in kit/third_party/mbedtls.
#
# Usage (from the repository root):
#   .\build.ps1 examples\showcase\showcase.c         # -> examples\showcase\showcase
#   .\build.ps1 examples\pump\pump.c                 # -> examples\pump\pump
#   .\build.ps1 app\app.c -Out app_v2                # output name, written next to the source
#   .\build.ps1 app\app.c -SkTool 'D:\SKTOOL7.1'     # SKTool installed somewhere else
# The compiler runs in the source's folder and is given bare file names: the Cygwin
# driver handles relative paths reliably, Windows drive paths less so. An app's own
# headers are therefore included relative to its .c file ("../../kit/hk.h").
param(
  [Parameter(Mandatory = $true)][string]$Source,
  [string]$Out,
  [string]$SkTool = $(if ($env:SKTOOL_DIR) { $env:SKTOOL_DIR } else { 'C:\Program Files (x86)\SKTOOL7.1' }),
  # neon-vfpv4 = Cortex-A7 (the SSC020A units, verified). tools/probe.sh suggests another
  # value for other CPUs (neon for a Cortex-A8); those are not tested.
  [string]$Fpu = 'neon-vfpv4',
  [int]$TimeoutSec = 60
)
$ErrorActionPreference = 'Stop'

$srcPath = (Resolve-Path $Source).Path
$srcDir  = Split-Path $srcPath -Parent
$srcName = Split-Path $srcPath -Leaf
if (-not $Out) { $Out = [IO.Path]::GetFileNameWithoutExtension($srcName) }

$tcDir = Join-Path $SkTool 'Marco\HMI4463\tmp'
if (-not (Test-Path (Join-Path $tcDir 'bin\arm-unknown-linux-musleabihf-gcc.exe'))) {
  throw "no toolchain at $tcDir - install SKTool 7.1, or pass -SkTool <its folder> (or set SKTOOL_DIR)"
}
# 8.3 short path: the Cygwin driver copes badly with the spaces in "Program Files (x86)".
$fso   = New-Object -ComObject Scripting.FileSystemObject
$tcWin = $fso.GetFolder($tcDir).ShortPath
$tc    = $tcWin -replace '\\', '/'
$gcc   = Join-Path $tcWin 'bin\arm-unknown-linux-musleabihf-gcc.exe'

# Mbed TLS (kit/third_party/mbedtls), for a program that defines HK_TLS before hk.h. A program
# without HK_TLS gets none of it: the linker takes nothing from a library that no code calls.
$mbDir = Join-Path $PSScriptRoot 'kit\third_party\mbedtls'
if (-not (Test-Path (Join-Path $mbDir 'lib\libmbedtls.a'))) { throw "no Mbed TLS libraries in $mbDir\lib (tools\Build-MbedTls.ps1 builds them)" }
$mb = $fso.GetFolder($mbDir).ShortPath -replace '\\', '/'     # quoted below: a folder may have no short name

$argList = @(
  '-static', '-O2', '-march=armv7-a', "-mfpu=$Fpu", '-mfloat-abi=hard', '-Wall',
  '-fuse-ld=bfd', "-B$tc/arm-unknown-linux-musleabihf/bin/",
  '--sysroot', "$tc/arm-unknown-linux-musleabihf/sysroot",
  '-isystem', "$tc/include", '-I', "`"$mb/include`"",
  '-o', $Out, $srcName,
  "-L`"$mb/lib`"", '-lmbedtls', '-lmbedx509', '-lmbedcrypto'
) -join ' '

$psi = New-Object Diagnostics.ProcessStartInfo $gcc, $argList
$psi.WorkingDirectory       = $srcDir
$psi.UseShellExecute        = $false
$psi.RedirectStandardError  = $true
$psi.RedirectStandardOutput = $true
$p   = [Diagnostics.Process]::Start($psi)
$err = $p.StandardError.ReadToEndAsync()
$std = $p.StandardOutput.ReadToEndAsync()

if (-not $p.WaitForExit($TimeoutSec * 1000)) {
  # Kill the compiler and anything it spawned (collect2 / ld), then fail loudly.
  Get-CimInstance Win32_Process -Filter "ParentProcessId=$($p.Id)" |
    ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
  Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
  throw "compiler timed out after ${TimeoutSec}s (collect2 loop? check -fuse-ld=bfd)"
}

$output = ($std.Result + $err.Result).Trim()
if ($output) { $output }
if ($p.ExitCode -ne 0) { throw "build failed (exit $($p.ExitCode))" }

$bin = Join-Path $srcDir $Out
"built $bin  ($((Get-Item $bin).Length) bytes, md5 $((Get-FileHash -Algorithm MD5 $bin).Hash.ToLower()))"
