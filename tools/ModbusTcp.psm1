# ModbusTcp.psm1 - READ-ONLY Modbus TCP reads from the PC, to check what an HMI program wrote
# into a PLC, independently of the HMI. There is deliberately no write function here.
#
#   Import-Module .\tools\ModbusTcp.psm1
#   Read-ModbusTcp -Ip 192.168.3.200 -Port 2000 -Function 3 -Address 40100 -Count 3
#   Read-SamkoonPlc -Ip 192.168.3.200 -Port 2000 -Name M100 -Count 3
#
# Addresses are Modbus protocol addresses counted from 0, as Samkoon's tools use them
# (D0 = 40000, not 40001). Port 502 is the Modbus standard; a Samkoon PLC set up in
# SamSoar2022 as a TCP slave answered on 2000 on our bench (docs/modbus.md).

$script:Tid = 0

<#
.SYNOPSIS
FC01 coils, FC02 discrete inputs, FC03 holding registers, FC04 input registers. Returns an
array of 0/1 (FC01/02) or 16-bit words (FC03/04). Throws on no reply or an exception reply.
#>
function Read-ModbusTcp {
    param([Parameter(Mandatory)][string]$Ip, [int]$Port = 502, [int]$Unit = 1,
          [Parameter(Mandatory)][ValidateSet(1, 2, 3, 4)][int]$Function,
          [Parameter(Mandatory)][ValidateRange(0, 65535)][int]$Address,
          [ValidateRange(1, 125)][int]$Count = 1, [int]$TimeoutMs = 1000)
    $script:Tid = ($script:Tid + 1) % 65536
    $t = $script:Tid
    $req = [byte[]]@((($t -shr 8) -band 255), ($t -band 255), 0, 0, 0, 6, $Unit, $Function,
                     (($Address -shr 8) -band 255), ($Address -band 255), (($Count -shr 8) -band 255), ($Count -band 255))
    $c = New-Object Net.Sockets.TcpClient
    try {
        $ia = $c.BeginConnect($Ip, $Port, $null, $null)
        if (-not $ia.AsyncWaitHandle.WaitOne($TimeoutMs)) { throw "no connection to ${Ip}:$Port" }
        $c.EndConnect($ia)
        $s = $c.GetStream()
        $s.Write($req, 0, $req.Length)
        $buf = New-Object byte[] 260; $n = 0
        $sw = [Diagnostics.Stopwatch]::StartNew()
        while ($sw.ElapsedMilliseconds -lt $TimeoutMs) {
            if ($s.DataAvailable) { $n += $s.Read($buf, $n, $buf.Length - $n) }
            if ($n -ge 9 -and $n -ge 6 + (([int]$buf[4] -shl 8) -bor $buf[5])) { break }
            Start-Sleep -Milliseconds 10
        }
    } finally { $c.Close() }
    if ($n -lt 9) { throw "no reply from ${Ip}:$Port (unit $Unit)" }
    if ($buf[7] -band 0x80) { throw "exception $($buf[8]) from ${Ip}:$Port (FC$Function, address $Address)" }
    if ($Function -le 2) {
        $bits = @()
        for ($i = 0; $i -lt $Count; $i++) { $bits += (($buf[9 + [math]::Floor($i / 8)] -shr ($i % 8)) -band 1) }
        return $bits
    }
    $words = @()
    # [int] first: PowerShell shifts a [byte] as a byte, so -shl 8 would drop the high byte
    for ($i = 0; $i -lt $buf[8] / 2; $i++) { $words += (([int]$buf[9 + 2 * $i] -shl 8) -bor $buf[10 + 2 * $i]) }
    return $words
}

<#
.SYNOPSIS
Read a Samkoon PLC by its own names: X/Y (numbered in OCTAL, X10 = the 9th input), M, D.
Samkoon map, protocol addresses from 0: X at 0 (FC02), Y at 10000 and M at 30000 (FC01),
D at 40000 (FC03). Returns 0/1 values for X/Y/M and words for D.
#>
function Read-SamkoonPlc {
    param([Parameter(Mandatory)][string]$Ip, [int]$Port = 502, [int]$Unit = 1,
          [Parameter(Mandatory)][string]$Name, [ValidateRange(1, 125)][int]$Count = 1)
    if ($Name -notmatch '^([XYMDxymd])(\d+)$') { throw "Read-SamkoonPlc: '$Name' is not X/Y/M/D followed by a number" }
    $area = $Matches[1].ToUpper(); $num = $Matches[2]
    if ($area -in 'X', 'Y') {
        if ($num -match '[89]') { throw "Read-SamkoonPlc: $Name - X and Y are numbered in octal (no 8 or 9)" }
        $n = [Convert]::ToInt32($num, 8)
    } else { $n = [int]$num }
    $map = @{ X = @(2, 0); Y = @(1, 10000); M = @(1, 30000); D = @(3, 40000) }
    $fc, $base = $map[$area]
    return Read-ModbusTcp -Ip $Ip -Port $Port -Unit $Unit -Function $fc -Address ($base + $n) -Count $Count
}

Export-ModuleMember -Function Read-ModbusTcp, Read-SamkoonPlc
