# Build-MbedTls.ps1 - rebuilds kit/third_party/mbedtls (headers + the three static libraries)
#                     from an Mbed TLS 3.6 release, with SKTool's ARM compiler and the kit's
#                     settings (kit/third_party/mbedtls/include/hk_mbedtls_config.h).
#
# Students do not need this: the kit ships the libraries already built. Run it to move to a newer
# 3.6.x release, or after changing hk_mbedtls_config.h.
#
#   1. Download the release file (mbedtls-3.6.x.tar.bz2, NOT the "Source code" zip: only the
#      release file has the generated sources) from https://github.com/Mbed-TLS/mbedtls/releases
#      and check its SHA-256 against the -sha256sum.txt file published beside it.
#   2. .\tools\Build-MbedTls.ps1 C:\Downloads\mbedtls-3.6.8.tar.bz2
#   3. Rebuild your programs, and update the version in kit/third_party/mbedtls/README.md.
#
# The release is unpacked into a new folder under %TEMP% and only compiled, never run.
param(
  [Parameter(Mandatory = $true)][string]$Tarball,
  [string]$SkTool = $(if ($env:SKTOOL_DIR) { $env:SKTOOL_DIR } else { 'C:\Program Files (x86)\SKTOOL7.1' }),
  [string]$Fpu = 'neon-vfpv4',
  [int]$TimeoutSec = 900
)
$ErrorActionPreference = 'Stop'

$repo  = Split-Path $PSScriptRoot -Parent
$kitMb = Join-Path $repo 'kit\third_party\mbedtls'
$tarPath = (Resolve-Path $Tarball).Path
$fso = New-Object -ComObject Scripting.FileSystemObject

$tcDir = Join-Path $SkTool 'Marco\HMI4463\tmp'
if (-not (Test-Path (Join-Path $tcDir 'bin\arm-unknown-linux-musleabihf-gcc.exe'))) {
  throw "no toolchain at $tcDir - install SKTool 7.1, or pass -SkTool <its folder> (or set SKTOOL_DIR)"
}
$tcWin = $fso.GetFolder($tcDir).ShortPath
$tc    = $tcWin -replace '\\', '/'
$gcc   = Join-Path $tcWin 'bin\arm-unknown-linux-musleabihf-gcc.exe'
$ar    = Join-Path $tcWin 'arm-unknown-linux-musleabihf\bin\ar.exe'

function Invoke-Tool([string]$exe, [string]$argList, [string]$dir) {
  $psi = New-Object Diagnostics.ProcessStartInfo $exe, $argList
  $psi.WorkingDirectory = $dir
  $psi.UseShellExecute = $false
  $psi.RedirectStandardError = $true
  $psi.RedirectStandardOutput = $true
  $p = [Diagnostics.Process]::Start($psi)
  $err = $p.StandardError.ReadToEndAsync()
  $std = $p.StandardOutput.ReadToEndAsync()
  if (-not $p.WaitForExit($TimeoutSec * 1000)) {
    Get-CimInstance Win32_Process -Filter "ParentProcessId=$($p.Id)" |
      ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
    Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
    throw "$([IO.Path]::GetFileName($exe)) timed out after ${TimeoutSec}s"
  }
  $out = ($std.Result + $err.Result).Trim()
  if ($p.ExitCode -ne 0) { throw "$([IO.Path]::GetFileName($exe)) failed (exit $($p.ExitCode)):`n$out" }
  $out
}

# ---- unpack into a new, empty folder
$work = Join-Path $env:TEMP ("mbedtls-build-" + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory $work | Out-Null
$src = Join-Path $work 'src'
$obj = Join-Path $work 'obj'
New-Item -ItemType Directory $src, $obj | Out-Null
& "$env:SystemRoot\System32\tar.exe" -xjf $tarPath -C $src
if ($LASTEXITCODE -ne 0) { throw "tar could not unpack $tarPath" }
$top = @(Get-ChildItem $src -Directory)
if ($top.Count -ne 1 -or -not (Test-Path (Join-Path $top[0].FullName 'library\Makefile'))) { throw "$tarPath is not an Mbed TLS release file" }
$mb = $top[0].FullName
$version = (Select-String -Path (Join-Path $mb 'include\mbedtls\build_info.h') -Pattern 'MBEDTLS_VERSION_STRING\s+"([^"]+)"').Matches[0].Groups[1].Value
if ($version -notlike '3.6.*') { throw "this is Mbed TLS $version; the kit's settings are written for 3.6.x" }
"Mbed TLS $version, unpacked in $work"

# ---- the headers: the release's include/mbedtls and include/psa, beside our settings file
$inc = Join-Path $kitMb 'include'
foreach ($d in 'mbedtls', 'psa') {
  $to = Join-Path $inc $d
  if (Test-Path $to) { Remove-Item -Recurse -Force $to }
  Copy-Item -Recurse (Join-Path $mb "include\$d") $to
}
Copy-Item (Join-Path $mb 'LICENSE') (Join-Path $kitMb 'LICENSE') -Force

# ---- which sources go in which library: as the release's own Makefile says
$make = Get-Content -Raw (Join-Path $mb 'library\Makefile')
function Get-Objs([string]$name) {
  $m = [regex]::Match($make, "(?ms)^$name=\s*\\\r?\n(.*?)^\s*#")
  if (-not $m.Success) { throw "no $name list in library/Makefile" }
  @([regex]::Matches($m.Groups[1].Value, '([A-Za-z0-9_]+)\.o') | ForEach-Object { $_.Groups[1].Value })
}
$libs = [ordered]@{ mbedcrypto = Get-Objs 'OBJS_CRYPTO'; mbedx509 = Get-Objs 'OBJS_X509'; mbedtls = Get-Objs 'OBJS_TLS' }

$incShort = ($fso.GetFolder($inc).ShortPath) -replace '\\', '/'
$libRel = ('../src/' + (Split-Path $mb -Leaf) + '/library')
$flags = @(
  '-c', '-O2', '-march=armv7-a', "-mfpu=$Fpu", '-mfloat-abi=hard',
  '--sysroot', "$tc/arm-unknown-linux-musleabihf/sysroot", '-isystem', "$tc/include",
  '-DMBEDTLS_CONFIG_FILE=<hk_mbedtls_config.h>', '-I', $incShort, '-I', $libRel
) -join ' '

$outLib = Join-Path $kitMb 'lib'
New-Item -ItemType Directory -Force $outLib | Out-Null
foreach ($lib in $libs.Keys) {
  $names = $libs[$lib]
  $files = ($names | ForEach-Object { "$libRel/$_.c" }) -join ' '
  "compiling lib$lib.a ($($names.Count) files)"
  $o = Invoke-Tool $gcc "$flags $files" $obj
  if ($o) { $o }
  $a = "lib$lib.a"
  if (Test-Path (Join-Path $obj $a)) { Remove-Item (Join-Path $obj $a) }
  Invoke-Tool $ar ("rcs $a " + (($names | ForEach-Object { "$_.o" }) -join ' ')) $obj | Out-Null
  Copy-Item (Join-Path $obj $a) (Join-Path $outLib $a) -Force
  $f = Get-Item (Join-Path $outLib $a)
  "  $a  $($f.Length) bytes, md5 $((Get-FileHash -Algorithm MD5 $f.FullName).Hash.ToLower())"
}
Remove-Item -Recurse -Force $work
"done: Mbed TLS $version in $kitMb"
