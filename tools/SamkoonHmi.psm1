# SamkoonHmi.psm1 - work with a Samkoon HMI over its telnet root shell from Windows PowerShell.
#
#   Import-Module .\tools\SamkoonHmi.psm1
#   $h = Connect-Hmi 192.168.3.100              # or set $env:SAMKOON_HMI_IP and leave it out
#   Invoke-Hmi $h 'uname -a'
#   Push-HmiFile $h .\examples\showcase\showcase /samkoon/custom/showcase.new -Executable
#   Save-HmiFile $h /user_data/bak/samkoon.tar .\backup\samkoon.tar
#   Get-HmiScreen $h .\screen.png
#   Close-Hmi $h
#
# The unit's telnet is root with no password, and that is the only way in this module uses.
# Files go over netcat (BusyBox nc on the unit listens, the PC connects), checked by md5.
# Keep every command line under about 1 KB: the unit's shell cuts longer lines.

function Read-HmiUntil($s, [string[]]$pats, [int]$ms) {
    $sb = New-Object Text.StringBuilder; $buf = New-Object byte[] 8192
    $dl = [DateTime]::UtcNow.AddMilliseconds($ms)
    while ([DateTime]::UtcNow -lt $dl) {
        if ($s.DataAvailable) {
            $n = $s.Read($buf, 0, $buf.Length)
            for ($i = 0; $i -lt $n; $i++) {
                $b = $buf[$i]
                if ($b -eq 255 -and ($i + 2) -lt $n) {          # telnet option: refuse it
                    $cmd = $buf[$i + 1]; $opt = $buf[$i + 2]; $i += 2
                    if ($cmd -eq 253) { $s.Write([byte[]]@(255, 252, $opt), 0, 3) }
                    elseif ($cmd -eq 251) { $s.Write([byte[]]@(255, 254, $opt), 0, 3) }
                    continue
                }
                if ($b -eq 13) { continue }
                if (($b -ge 32 -and $b -lt 127) -or $b -eq 10) { [void]$sb.Append([char]$b) }
            }
            foreach ($p in $pats) { if ($sb.ToString() -match $p) { return $sb.ToString() } }
        } else { Start-Sleep -Milliseconds 50 }
    }
    return $sb.ToString()
}

function Send-HmiLine($s, [string]$line) {
    $x = [Text.Encoding]::ASCII.GetBytes($line + "`n"); $s.Write($x, 0, $x.Length); $s.Flush()
}

<#
.SYNOPSIS
Open a telnet session as root. Returns $null if the unit does not answer within TimeoutMs, with a
warning that says why (-Quiet leaves the warning out, for loops that wait for a reboot).
#>
function Connect-Hmi {
    param([string]$Ip = $env:SAMKOON_HMI_IP, [int]$TimeoutMs = 1500, [switch]$Quiet)
    if (-not $Ip) { throw 'Connect-Hmi: give the HMI address, or set $env:SAMKOON_HMI_IP' }
    $hint = 'Is it the HMI''s address (not the PLC''s), and is the Ethernet cable in?'
    $c = New-Object Net.Sockets.TcpClient
    $ia = $c.BeginConnect($Ip, 23, $null, $null)
    if (-not $ia.AsyncWaitHandle.WaitOne($TimeoutMs)) {
        $c.Close()
        if (-not $Quiet) { Write-Warning "Connect-Hmi: nothing answered on $Ip port 23 within $TimeoutMs ms. $hint" }
        return $null
    }
    try { $c.EndConnect($ia) } catch {
        $c.Close()
        if (-not $Quiet) { Write-Warning "Connect-Hmi: $Ip refused telnet (port 23), so it is not a unit this kit can reach. $hint" }
        return $null
    }
    $s = $c.GetStream()
    [void](Read-HmiUntil $s @('login:') 6000); Send-HmiLine $s 'root'
    $r = Read-HmiUntil $s @('#', 'Password:') 6000
    if ($r -match 'Password:') { Send-HmiLine $s ''; [void](Read-HmiUntil $s @('#') 5000) }
    return @{ Client = $c; Stream = $s; Ip = $Ip }
}

<#
.SYNOPSIS
Run a shell command on the unit and return its output (stdout and stderr). Waits up to TimeoutMs.
#>
function Invoke-Hmi {
    param([Parameter(Mandatory)]$Hmi, [Parameter(Mandatory)][string]$Command, [int]$TimeoutMs = 15000)
    if ($Command.Length -gt 900) { throw 'Invoke-Hmi: keep a command under ~900 characters; the unit cuts longer lines' }
    Send-HmiLine $Hmi.Stream ($Command + " 2>&1; echo EN''DMK")
    $o = Read-HmiUntil $Hmi.Stream @('(?m)^ENDMK') $TimeoutMs
    # Drop the shell's echo of the command, up to the marker in it. The echo wraps every 80
    # columns, and a wrap can fall inside the marker, so allow white space between its letters.
    $o = $o -replace '(?s)^.*?E\s*N\s*''\s*''\s*D\s*M\s*K\s*', ''
    return ($o -replace '(?ms)^ENDMK.*\z', '').Trim()    # the marker and the prompt after it
}

function Close-Hmi {
    param([Parameter(Mandatory)]$Hmi)
    try { Send-HmiLine $Hmi.Stream 'exit' } catch {}
    $Hmi.Client.Close()
}

<#
.SYNOPSIS
Copy a file from the PC to the unit and compare md5 sums. -Executable sets mode 755 after a match.
Push a running program under a new name (app.new) and mv it into place: a running binary
cannot be overwritten.
#>
function Push-HmiFile {
    param([Parameter(Mandatory)]$Hmi, [Parameter(Mandatory)][string]$LocalPath,
          [Parameter(Mandatory)][string]$RemotePath, [switch]$Executable, [int]$Port = 5005)
    $path = (Resolve-Path $LocalPath).Path
    $sender = {
        param($ip, $port, $path)
        $dl = [DateTime]::UtcNow.AddSeconds(20); $cli = $null
        while ([DateTime]::UtcNow -lt $dl) {
            try { $cli = New-Object Net.Sockets.TcpClient; $cli.Connect($ip, $port); break }
            catch { $cli = $null; Start-Sleep -Milliseconds 300 }
        }
        if (-not $cli) { return 'CONNECT_FAIL' }
        $bytes = [IO.File]::ReadAllBytes($path); $ns = $cli.GetStream(); $ns.Write($bytes, 0, $bytes.Length); $ns.Flush()
        $cli.Client.Shutdown([Net.Sockets.SocketShutdown]::Send); Start-Sleep -Milliseconds 500; $cli.Close()
        "SENT $($bytes.Length)"
    }
    $job = Start-Job -ScriptBlock $sender -ArgumentList $Hmi.Ip, $Port, $path
    Start-Sleep -Seconds 1
    [void](Invoke-Hmi $Hmi "nc -l -p $Port > $RemotePath" 60000)
    Wait-Job $job -Timeout 30 | Out-Null; $sent = Receive-Job $job; Remove-Job $job -Force
    $local = (Get-FileHash $path -Algorithm MD5).Hash.ToLower()
    $remote = ((Invoke-Hmi $Hmi "md5sum $RemotePath") -split '\s+')[0]
    $match = $local -eq $remote
    if ($match -and $Executable) { [void](Invoke-Hmi $Hmi "chmod 755 $RemotePath") }
    return [pscustomobject]@{ Sent = $sent; Local = $local; Remote = $remote; Match = $match }
}

<#
.SYNOPSIS
Copy a file from the unit to the PC and compare md5 sums (backups, logs). Reads exactly the
file's size, then closes; the unit's nc exits when the PC does.
#>
function Save-HmiFile {
    param([Parameter(Mandatory)]$Hmi, [Parameter(Mandatory)][string]$RemotePath,
          [Parameter(Mandatory)][string]$LocalPath, [int]$Port = 5007, [int]$TimeoutSec = 300)
    $size = Invoke-Hmi $Hmi "wc -c < $RemotePath"
    if ($size -notmatch '^\s*(\d+)\s*$') { throw "Save-HmiFile: cannot read the size of $RemotePath ($size)" }
    $len = [long]$Matches[1]
    Send-HmiLine $Hmi.Stream "nc -l -p $Port < $RemotePath; echo EN''DMK"
    Start-Sleep -Milliseconds 800
    $cli = $null
    for ($i = 0; $i -lt 20 -and -not $cli; $i++) {
        try { $cli = New-Object Net.Sockets.TcpClient; $cli.Connect($Hmi.Ip, $Port) }
        catch { $cli = $null; Start-Sleep -Milliseconds 300 }
    }
    if (-not $cli) { throw 'Save-HmiFile: could not connect to the unit' }
    $out = [IO.Path]::GetFullPath($LocalPath)
    $fs = [IO.File]::Create($out); $ns = $cli.GetStream(); $buf = New-Object byte[] 65536; $got = 0L
    $dl = [DateTime]::UtcNow.AddSeconds($TimeoutSec)
    try {
        while ($got -lt $len -and [DateTime]::UtcNow -lt $dl) {
            $n = $ns.Read($buf, 0, [int][Math]::Min($buf.Length, $len - $got)); if ($n -le 0) { break }
            $fs.Write($buf, 0, $n); $got += $n
        }
    } finally { $fs.Close(); $cli.Close() }
    [void](Read-HmiUntil $Hmi.Stream @('(?m)^ENDMK') 5000)
    $local = (Get-FileHash $out -Algorithm MD5).Hash.ToLower()
    $remote = ((Invoke-Hmi $Hmi "md5sum $RemotePath") -split '\s+')[0]
    return [pscustomobject]@{ Path = $out; Bytes = $got; Local = $local; Remote = $remote; Match = ($got -eq $len -and $local -eq $remote) }
}

<#
.SYNOPSIS
The framebuffer's geometry from sysfs: Width, Height, Stride (bytes a line), Bpp.
#>
function Get-HmiDisplay {
    param([Parameter(Mandatory)]$Hmi)
    $o = Invoke-Hmi $Hmi 'cd /sys/class/graphics/fb0 && echo "$(cat modes) $(cat stride) $(cat bits_per_pixel)"'
    if ($o -notmatch '(\d+)x(\d+)\S*\s+(\d+)\s+(\d+)') { throw "Get-HmiDisplay: cannot read fb0 ($o)" }
    return [pscustomobject]@{ Width = [int]$Matches[1]; Height = [int]$Matches[2]; Stride = [int]$Matches[3]; Bpp = [int]$Matches[4] }
}

<#
.SYNOPSIS
Save what the panel shows as a PNG on the PC. Read-only: the running program is not disturbed.
32-bit framebuffers only (BGRA, as on the SSC020A units).
#>
function Get-HmiScreen {
    param([Parameter(Mandatory)]$Hmi, [Parameter(Mandatory)][string]$PngPath, [int]$Port = 5006)
    $d = Get-HmiDisplay $Hmi
    if ($d.Bpp -ne 32) { throw "Get-HmiScreen: $($d.Bpp) bpp is not supported (32 only)" }
    $len = $d.Stride * $d.Height
    Send-HmiLine $Hmi.Stream "dd if=/dev/fb0 bs=$($d.Stride) count=$($d.Height) 2>/dev/null | nc -l -p $Port; echo EN''DMK"
    Start-Sleep -Milliseconds 800
    $cli = $null
    for ($i = 0; $i -lt 20 -and -not $cli; $i++) {
        try { $cli = New-Object Net.Sockets.TcpClient; $cli.Connect($Hmi.Ip, $Port) }
        catch { $cli = $null; Start-Sleep -Milliseconds 300 }
    }
    if (-not $cli) { throw 'Get-HmiScreen: could not connect to the unit' }
    $ns = $cli.GetStream(); $buf = New-Object byte[] $len; $got = 0
    $dl = [DateTime]::UtcNow.AddSeconds(30)
    while ($got -lt $len -and [DateTime]::UtcNow -lt $dl) {
        $n = $ns.Read($buf, $got, $len - $got); if ($n -le 0) { break }; $got += $n
    }
    $cli.Close()
    [void](Read-HmiUntil $Hmi.Stream @('(?m)^ENDMK') 5000)
    if ($got -ne $len) { throw "Get-HmiScreen: got $got of $len bytes" }
    Add-Type -AssemblyName System.Drawing
    $bmp = New-Object Drawing.Bitmap $d.Width, $d.Height, ([Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $bd = $bmp.LockBits((New-Object Drawing.Rectangle 0, 0, $d.Width, $d.Height),
                        [Drawing.Imaging.ImageLockMode]::WriteOnly, $bmp.PixelFormat)
    for ($y = 0; $y -lt $d.Height; $y++) {              # line by line: the strides may differ
        [Runtime.InteropServices.Marshal]::Copy($buf, $y * $d.Stride, [IntPtr]($bd.Scan0.ToInt64() + $y * $bd.Stride), $d.Width * 4)
    }
    $bmp.UnlockBits($bd)
    $out = [IO.Path]::GetFullPath($PngPath)
    $bmp.Save($out, [Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
    return $out
}

<#
.SYNOPSIS
One pixel of the framebuffer as "bb gg rr aa" (byte order on the SSC020A units: B, G, R, A).
#>
function Get-HmiPixel {
    param([Parameter(Mandatory)]$Hmi, [int]$X, [int]$Y)
    $d = Get-HmiDisplay $Hmi
    $skip = $Y * ($d.Stride / 4) + $X
    return ((Invoke-Hmi $Hmi "dd if=/dev/fb0 bs=4 skip=$skip count=1 2>/dev/null | od -An -tx1") -split "`n")[0].Trim()
}

<#
.SYNOPSIS
Reboot the unit. With -Wait, wait for telnet to answer again (up to TimeoutSec) and return the
new session, or $null. Telnet has come back 15 to 70 s after a reboot; allow 70 s before
deciding a unit is unreachable.
#>
function Restart-Hmi {
    param([Parameter(Mandatory)]$Hmi, [switch]$Wait, [int]$TimeoutSec = 150)
    $ip = $Hmi.Ip
    Send-HmiLine $Hmi.Stream 'reboot'
    Start-Sleep -Seconds 2
    $Hmi.Client.Close()
    if (-not $Wait) { return }
    $t0 = Get-Date
    Start-Sleep -Seconds 10
    while (((Get-Date) - $t0).TotalSeconds -lt $TimeoutSec) {
        $h = Connect-Hmi -Ip $ip -Quiet
        if ($h) { return $h }
        Start-Sleep -Seconds 3
    }
    Write-Warning "Restart-Hmi: $ip did not answer telnet within $TimeoutSec s of the reboot"
    return $null
}

Export-ModuleMember -Function Connect-Hmi, Invoke-Hmi, Close-Hmi, Push-HmiFile, Save-HmiFile,
    Get-HmiDisplay, Get-HmiScreen, Get-HmiPixel, Restart-Hmi
