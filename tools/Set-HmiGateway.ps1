<#
.SYNOPSIS
Put the MQTT gateway's settings file on a Samkoon HMI.

.DESCRIPTION
Copies the file to the panel, lets the program there check it (--check), and puts it in place
only if it is good; the gateway uses it within some seconds, with no restart. A file with a
mistake changes nothing: the message names the line. The format is in docs/mqtt.md.

The folder and the program are read from the boot launcher on the panel (docs/launcher.md).

Exit codes: 0 done, 1 the file has a mistake, 2 it could not be done.

.EXAMPLE
.\tools\Set-HmiGateway.ps1 examples\gateway\gateway.json -Hmi 192.168.1.100
.EXAMPLE
.\tools\Set-HmiGateway.ps1 gateway.json -CaFile my-ca.pem -Hmi 192.168.1.100
For a broker with TLS and its own CA: copies my-ca.pem beside the settings file first, so that
"ca": "my-ca.pem" in it can be checked. The CA file holds no secret.
.EXAMPLE
.\tools\Set-HmiGateway.ps1 -Remove -Hmi 192.168.1.100
Takes the file away: the gateway says "offline" and stops, the screens go on.
#>
param(
    [string]$File,
    [string]$Hmi = $env:SAMKOON_HMI_IP,
    [string]$CaFile,
    [switch]$Remove
)
$ErrorActionPreference = 'Stop'
if (-not $Hmi) { Write-Host 'Give the panel''s address: -Hmi 192.168.1.100 (or set SAMKOON_HMI_IP)'; exit 2 }
if (-not $Remove -and -not ($File -and (Test-Path $File -PathType Leaf))) { Write-Host "No such file: $File"; exit 2 }
if ($CaFile -and -not (Test-Path $CaFile -PathType Leaf)) { Write-Host "No such file: $CaFile"; exit 2 }
if ($CaFile -and (Split-Path $CaFile -Leaf) -notmatch '^[A-Za-z0-9._-]+$') { Write-Host 'The CA file name may hold letters, digits, dot, dash and underscore only'; exit 2 }
Import-Module (Join-Path $PSScriptRoot 'SamkoonHmi.psm1') -Force

$code = 2
$s = Connect-Hmi $Hmi
try {
    $set = Invoke-Hmi $s 'grep -E "^(APP|APP_DIR)=" /samkoon/samkoonhmi_launch.sh'
    if ("$set" -notmatch '(?m)^APP=(\S+)') { Write-Host 'This panel has no boot launcher of ours (docs/launcher.md).'; exit 2 }
    $app = $Matches[1]
    $dir = if ("$set" -match '(?m)^APP_DIR=(\S+)') { $Matches[1] } else { '/samkoon/custom' }

    if ($Remove) {
        Invoke-Hmi $s "rm -f $dir/gateway.json" | Out-Null
        Write-Host "$dir/gateway.json is gone; the gateway stops within some seconds."
        $code = 0
    } else {
        if ($CaFile) {
            $ca = Split-Path $CaFile -Leaf
            $r = Push-HmiFile $s (Resolve-Path $CaFile).Path "$dir/$ca"
            if (-not $r.Match) { Write-Host "The copy of $ca on the panel is not the same as the file. Nothing was changed."; exit 2 }
            Write-Host "$dir/$ca is on the panel"
        }
        $r = Push-HmiFile $s (Resolve-Path $File).Path "$dir/gateway.json.new"
        if (-not $r.Match) { Write-Host 'The copy on the panel is not the same as the file. Nothing was changed.'; exit 2 }
        $out = "$(Invoke-Hmi $s "cd $dir && ./$app --check gateway.json.new; echo EXIT=`$?")"
        $text = ($out -replace 'gateway\.json\.new', 'gateway.json' -replace '\s*EXIT=\d+\s*$', '').Trim()
        if ($out -match 'EXIT=0\s*$') {
            Invoke-Hmi $s "mv $dir/gateway.json.new $dir/gateway.json" | Out-Null
            Write-Host $text
            Start-Sleep 7                                # it looks every 2 s, then connects
            Write-Host "`nThe program's log:"
            Write-Host (Invoke-Hmi $s "grep -E '^gateway: |mqtt: ' /tmp/$app.log | tail -n 3")
            $code = 0
        } else {
            Invoke-Hmi $s "rm -f $dir/gateway.json.new" | Out-Null
            Write-Host $text
            Write-Host "`nNothing was changed on the panel."
            $code = if ($out -match 'EXIT=1\s*$') { 1 } else { 2 }
        }
    }
} finally { Close-Hmi $s }
exit $code
