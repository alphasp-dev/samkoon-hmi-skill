<#
.SYNOPSIS
Test a program on a Samkoon HMI from one test file, with nobody at the panel.

.DESCRIPTION
Builds the program, swaps it in for the one the boot launcher runs, waits for its ready line,
then runs the test file's steps: taps and drags written into the touch device, PLC reads from
the PC, log matches, screenshots and pixel checks. Then it runs the cleanup steps, checks
that every watched PLC address is back to its starting value, puts the original program back
and reports PASS or FAIL. The test file format is in docs/testing.md; an example is
tests/showcase-set-reset.json.

The harness never writes the PLC. The only writes are the ones the program under test makes
when it is tapped. The watched addresses must hold their start values before the run (or
nothing is changed and the run stops) and again after the cleanup (or the run fails).

Exit codes: 0 passed; 1 failed; 2 not run, nothing on the unit was changed; 3 the unit could
not be put back as it was (read what the report says before anything else).

.EXAMPLE
.\tools\Test-HmiApp.ps1 tests\showcase-set-reset.json -Hmi 192.168.1.100
.EXAMPLE
.\tools\Test-HmiApp.ps1 tests\showcase-set-reset.json -DryRun
Checks the test file and builds, without contacting the unit.
.EXAMPLE
.\tools\Test-HmiApp.ps1 tests\showcase-set-reset.json -Source examples\minimal\minimal.c
The same test against another program: it must fail.
#>
param(
    [Parameter(Mandatory)][string]$TestFile,
    [string]$Hmi = $env:SAMKOON_HMI_IP,
    [string]$Source,                 # build this instead of the test file's "source"
    [string]$OutDir,                 # default tests\out\<test>-<time>
    [switch]$DryRun
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
Import-Module (Join-Path $PSScriptRoot 'SamkoonHmi.psm1') -Force
Import-Module (Join-Path $PSScriptRoot 'ModbusTcp.psm1') -Force

# ---------------------------------------------------------------- the test file

$STEP_FIELDS = @{                    # required fields of each kind of step
    tap         = @('x', 'y')
    hold        = @('x', 'y', 'ms')
    drag        = @('x1', 'y1', 'x2', 'y2')
    cutPlc      = @('ms')
    wait        = @('ms')
    expectPlc   = @('name', 'value')
    keepsPlc    = @('name', 'value', 'forMs')
    expectLog   = @('match')
    noLog       = @('match')
    screenshot  = @('file')
    expectPixel = @('x', 'y', 'bgra')
}
$STEP_OPTIONAL = @('do', 'note', 'withinMs', 'tolerance')
$TOP_FIELDS = @('name', 'note', 'source', 'app', 'ready', 'readyTimeoutSec', 'plc', 'watch', 'steps', 'cleanup')

function Test-HasProp($o, [string]$n) { return $null -ne $o -and ($o.PSObject.Properties.Name -contains $n) }
function Get-Prop($o, [string]$n, $default) { if (Test-HasProp $o $n) { return $o.$n } return $default }
function Test-IsInt($v) { return ($v -is [int]) -or ($v -is [long]) }

function Test-PlcName([string]$n) {
    if ($n -notmatch '^([XYMD])(\d+)$') { return "'$n' is not X, Y, M or D followed by a number" }
    if ($Matches[1] -in 'X', 'Y' -and $Matches[2] -match '[89]') { return "'$n': X and Y are numbered in octal (no 8 or 9)" }
    return $null
}

function Get-TestProblems($test) {
    $p = New-Object Collections.Generic.List[string]
    foreach ($f in $test.PSObject.Properties.Name) { if ($f -cnotin $TOP_FIELDS) { $p.Add("unknown field '$f' (fields: $($TOP_FIELDS -join ', '))") } }
    $missing = @('name', 'source', 'app', 'steps' | Where-Object { -not (Test-HasProp $test $_) })
    if ($missing.Count) { $p.Add("missing $($missing -join ', ')"); return $p }
    if ([string]$test.app -notmatch '^[A-Za-z0-9_.-]+$') { $p.Add("app '$($test.app)': the program's file name, as APP= in the launcher") }
    if ((Test-HasProp $test 'readyTimeoutSec') -and -not ((Test-IsInt $test.readyTimeoutSec) -and $test.readyTimeoutSec -ge 1 -and $test.readyTimeoutSec -le 300)) {
        $p.Add('readyTimeoutSec: a whole number of seconds, 1 to 300')
    }
    $usesPlc = $false
    foreach ($phase in 'steps', 'cleanup') {
        $list = @(Get-Prop $test $phase @())
        if ($phase -eq 'steps' -and $list.Count -eq 0) { $p.Add('steps: at least one') }
        for ($i = 0; $i -lt $list.Count; $i++) {
            $s = $list[$i]; $at = "$phase $($i + 1)"
            $kind = [string](Get-Prop $s 'do' '')
            if (-not ($STEP_FIELDS.Keys -ccontains $kind)) { $p.Add("${at}: 'do' is '$kind', not one of $($STEP_FIELDS.Keys -join ', ')"); continue }
            foreach ($f in $s.PSObject.Properties.Name) {
                if ($f -cnotin ($STEP_FIELDS[$kind] + $STEP_OPTIONAL)) { $p.Add("${at} ${kind}: unknown field '$f'") }
            }
            $missing = @($STEP_FIELDS[$kind] | Where-Object { -not (Test-HasProp $s $_) })
            if ($missing.Count) { $p.Add("${at} ${kind}: missing $($missing -join ', ')"); continue }
            switch -CaseSensitive ($kind) {
                { $_ -in 'tap', 'hold', 'drag', 'expectPixel' } {
                    foreach ($f in @($STEP_FIELDS[$kind] | Where-Object { $_ -notin 'bgra', 'ms' })) {
                        if (-not ((Test-IsInt $s.$f) -and $s.$f -ge 0 -and $s.$f -lt 4096)) { $p.Add("${at} ${kind}: $f must be a pixel, 0 or more") }
                    }
                }
                { $_ -in 'hold', 'cutPlc' } { if (-not ((Test-IsInt $s.ms) -and $s.ms -ge 100 -and $s.ms -le 60000)) { $p.Add("${at} ${kind}: ms from 100 to 60000") } }
                'wait' { if (-not ((Test-IsInt $s.ms) -and $s.ms -ge 0 -and $s.ms -le 600000)) { $p.Add("${at} wait: ms from 0 to 600000") } }
                { $_ -in 'expectPlc', 'keepsPlc' } {
                    $usesPlc = $true
                    $e = Test-PlcName ([string]$s.name); if ($e) { $p.Add("${at} ${kind}: $e") }
                    if (-not (Test-IsInt $s.value)) { $p.Add("${at} ${kind}: value must be a whole number") }
                }
                'keepsPlc' { if (-not ((Test-IsInt $s.forMs) -and $s.forMs -ge 200 -and $s.forMs -le 60000)) { $p.Add("${at} keepsPlc: forMs from 200 to 60000") } }
                'cutPlc' { $usesPlc = $true }
                { $_ -in 'expectLog', 'noLog' } {
                    try { [void][regex]::new([string]$s.match) } catch { $p.Add("${at} ${kind}: match is not a valid regular expression") }
                }
                'screenshot' { if ([string]$s.file -notmatch '^[A-Za-z0-9_.-]+\.png$') { $p.Add("${at} screenshot: file is a plain name ending in .png") } }
                'expectPixel' {
                    if ([string]$s.bgra -notmatch '^[0-9a-fA-F]{2}( [0-9a-fA-F]{2}){3}$') { $p.Add("${at} expectPixel: bgra is four hex bytes, 'bb gg rr aa'") }
                }
            }
            if ((Test-HasProp $s 'withinMs') -and -not ((Test-IsInt $s.withinMs) -and $s.withinMs -ge 0 -and $s.withinMs -le 60000)) { $p.Add("${at} ${kind}: withinMs from 0 to 60000") }
            if ((Test-HasProp $s 'tolerance') -and -not ((Test-IsInt $s.tolerance) -and $s.tolerance -ge 0 -and $s.tolerance -le 255)) { $p.Add("${at} ${kind}: tolerance from 0 to 255") }
        }
    }
    $watch = Get-Prop $test 'watch' $null
    if ($watch) {
        foreach ($w in $watch.PSObject.Properties) {
            $e = Test-PlcName $w.Name; if ($e) { $p.Add("watch: $e") }
            if ($null -ne $w.Value -and -not (Test-IsInt $w.Value)) { $p.Add("watch $($w.Name): a whole number (the value it must hold at the start), or null (any)") }
        }
    }
    if ($usesPlc -or ($watch -and @($watch.PSObject.Properties).Count)) {
        $plc = Get-Prop $test 'plc' $null
        if (-not (Test-HasProp $plc 'ip')) { $p.Add("plc: give the PLC's ip (and port, unit) to read it from the PC") }
        if ((Test-HasProp $plc 'port') -and -not (Test-IsInt $plc.port)) { $p.Add('plc: port must be a number') }
        if ((Test-HasProp $plc 'unit') -and -not (Test-IsInt $plc.unit)) { $p.Add('plc: unit must be a number') }
    }
    return $p
}

function Format-Step($s) {
    $d = switch -CaseSensitive ([string]$s.do) {
        'tap'         { "tap $($s.x) $($s.y)" }
        'hold'        { "hold $($s.x) $($s.y) for $($s.ms) ms" }
        'cutPlc'      { "cut the HMI off from the PLC for $($s.ms) ms" }
        'keepsPlc'    { "$($s.name) = $($s.value) and stays so for $($s.forMs) ms" }
        'drag'        { "drag $($s.x1) $($s.y1) to $($s.x2) $($s.y2)" }
        'wait'        { "wait $($s.ms) ms" }
        'expectPlc'   { "$($s.name) = $($s.value) within $(Get-Prop $s 'withinMs' 2000) ms" }
        'expectLog'   { "log /$($s.match)/ within $(Get-Prop $s 'withinMs' 2000) ms" }
        'noLog'       { "no log line /$($s.match)/ since the start" }
        'screenshot'  { "screenshot $($s.file)" }
        'expectPixel' { "pixel $($s.x),$($s.y) = $($s.bgra) +/-$(Get-Prop $s 'tolerance' 0) within $(Get-Prop $s 'withinMs' 1000) ms" }
    }
    if (Test-HasProp $s 'note') { $d += "  ($($s.note))" }
    return $d
}

function Build-Program([string]$src) {
    $path = (Resolve-Path $src).Path
    $out = & (Join-Path $repo 'build.ps1') $path
    $out | ForEach-Object { Write-Host "  $_" }
    $bin = Join-Path (Split-Path $path -Parent) ([IO.Path]::GetFileNameWithoutExtension($path))
    return [pscustomobject]@{ Path = $bin; Bytes = (Get-Item $bin).Length; Md5 = (Get-FileHash $bin -Algorithm MD5).Hash.ToLower() }
}

# ---------------------------------------------------------------- the unit

function Invoke-HmiRc([string]$cmd, [int]$TimeoutMs = 15000) {
    $o = Invoke-Hmi $script:h "$cmd; echo RC=`$?" $TimeoutMs
    $rc = -1
    if ($o -match '(?m)^RC=(\d+)\s*$') { $rc = [int]$Matches[1] }
    return [pscustomobject]@{ Out = ($o -replace '(?m)^RC=\d+\s*$', '').Trim(); Rc = $rc }
}

function Get-LogSize {
    $s = Invoke-Hmi $script:h "wc -c 2>/dev/null < $($script:log) || echo 0"
    if ($s -match '(\d+)') { return [long]$Matches[1] } return 0L
}

# The log from byte $from on (its last 400 lines). The launcher empties the log at a restart
# once it passes 1 MB; the log is then far shorter than $from, so read it from the start.
# (tail -c +N, or dd where a BusyBox build lacks it.)
function Get-LogSince([long]$from) {
    $cmd = 'n=@N; s=$(wc -c 2>/dev/null < @L); [ ${s:-0} -lt $n ] && n=0; { tail -c +$((n+1)) @L 2>/dev/null || dd if=@L bs=1 skip=$n 2>/dev/null; } | tail -n 400'
    return Invoke-Hmi $script:h $cmd.Replace('@N', [string]$from).Replace('@L', $script:log)
}

function Get-AppPid {
    $o = Invoke-Hmi $script:h "pidof $($script:app)"
    if ($o -match '(\d+)') { return [int]$Matches[1] } return 0
}

function Wait-Ready([long]$from, [int]$sec) {
    $sw = [Diagnostics.Stopwatch]::StartNew(); $text = ''
    $pat = '(?m)^' + [regex]::Escape($script:ready) + '\s*$'
    while ($sw.Elapsed.TotalSeconds -lt $sec) {
        $text = Get-LogSince $from
        if ($text -match $pat) { return [pscustomobject]@{ Ok = $true; Sec = $sw.Elapsed.TotalSeconds; AppPid = (Get-AppPid); Text = $text } }
        Start-Sleep -Milliseconds 500
    }
    return [pscustomobject]@{ Ok = $false; Sec = $sw.Elapsed.TotalSeconds; AppPid = 0; Text = $text }
}

function Read-PlcValue([string]$name) {
    return [int](@(Read-SamkoonPlc -Ip $script:plcIp -Port $script:plcPort -Unit $script:plcUnit -Name $name -Count 1)[0])
}

function ConvertTo-PlcWord([int]$v) { if ($v -lt 0) { return $v + 65536 } return $v }

function Get-LastLines([string]$text, [int]$n) {
    $l = @($text -split "`n" | Where-Object { $_ -ne '' })
    if ($l.Count -gt $n) { $l = $l[($l.Count - $n)..($l.Count - 1)] }
    return ($l -join ' | ')
}

# ---------------------------------------------------------------- the steps

function Invoke-Step($s) {
    $ok = $true; $detail = ''
    switch -CaseSensitive ([string]$s.do) {
        'tap' {
            $script:mark = Get-LogSize
            $r = Invoke-HmiRc "/tmp/hk_inject --tap $($s.x) $($s.y)"
            $ok = $r.Rc -eq 0; if (-not $ok) { $detail = "hk_inject: $($r.Out)" }
            $script:injected++
            Start-Sleep -Milliseconds 300            # a press and a release; let the program draw
        }
        'hold' {                                     # returns at once: the next steps run while it is held
            $script:mark = Get-LogSize
            $r = Invoke-HmiRc "{ /tmp/hk_inject --hold $($s.x) $($s.y) $($s.ms) >/dev/null 2>&1 & }"
            $ok = $r.Rc -eq 0; if (-not $ok) { $detail = "hk_inject: $($r.Out)" }
            $script:injected++
        }
        # A wrong hardware address for the PLC on the HMI: requests and answers go nowhere, as
        # with a pulled cable, while telnet and the PC's own reads of the PLC go on. The unit
        # puts it right by itself after the time. Returns at once.
        'cutPlc' {
            $script:mark = Get-LogSize
            $ip = $script:plcIp; $us = [int]$s.ms * 1000
            $r = Invoke-HmiRc "arp -s $ip 02:00:00:00:00:99 && { (usleep $us; arp -d $ip) >/dev/null 2>&1 & }"
            $script:wasCut = $true
            $ok = $r.Rc -eq 0; if (-not $ok) { $detail = "arp: $($r.Out)" }
        }
        'keepsPlc' {
            $want = ConvertTo-PlcWord ([int]$s.value)
            $sw = [Diagnostics.Stopwatch]::StartNew(); $reads = 0
            do {
                try { $v = Read-PlcValue $s.name } catch { $ok = $false; $detail = $_.Exception.Message; break }
                $reads++
                if ($v -ne $want) { $ok = $false; $detail = "read $v after $([math]::Round($sw.Elapsed.TotalSeconds, 1)) s"; break }
                Start-Sleep -Milliseconds 50
            } while ($sw.ElapsedMilliseconds -lt $s.forMs)
            if ($ok) { $detail = "$reads reads" }
        }
        'drag' {
            $script:mark = Get-LogSize
            $r = Invoke-HmiRc "/tmp/hk_inject --drag $($s.x1) $($s.y1) $($s.x2) $($s.y2)"
            $ok = $r.Rc -eq 0; if (-not $ok) { $detail = "hk_inject: $($r.Out)" }
            $script:injected++
            Start-Sleep -Milliseconds 300
        }
        'wait' { Start-Sleep -Milliseconds $s.ms }
        'expectPlc' {
            $want = ConvertTo-PlcWord ([int]$s.value)
            $sw = [Diagnostics.Stopwatch]::StartNew(); $last = 'no reply'
            do {
                try { $v = Read-PlcValue $s.name; $last = "$v"; if ($v -eq $want) { break } }
                catch { $last = $_.Exception.Message }
                Start-Sleep -Milliseconds 200
            } while ($sw.ElapsedMilliseconds -lt (Get-Prop $s 'withinMs' 2000))
            $ok = $last -eq "$want"
            $detail = if ($ok) { "after $([math]::Round($sw.Elapsed.TotalSeconds, 1)) s" } else { "read $last" }
        }
        'expectLog' {
            $sw = [Diagnostics.Stopwatch]::StartNew(); $text = ''
            do {
                $text = Get-LogSince $script:mark
                if ($text -match $s.match) { break }
                Start-Sleep -Milliseconds 300
            } while ($sw.ElapsedMilliseconds -lt (Get-Prop $s 'withinMs' 2000))
            $ok = $text -match $s.match
            $detail = if ($ok) { "'$($Matches[0])'" } else { "not found; the log since the last tap ends: $(Get-LastLines $text 4)" }
        }
        'noLog' {
            $text = Get-LogSince $script:startOffset
            $ok = $text -notmatch $s.match
            if (-not $ok) { $detail = "found '$($Matches[0])'" }
        }
        'screenshot' {
            $file = Get-HmiScreen $script:h (Join-Path $script:outDir $s.file)
            $detail = $file
        }
        'expectPixel' {
            $want = @([string]$s.bgra -split ' ' | ForEach-Object { [Convert]::ToInt32($_, 16) })
            $tol = Get-Prop $s 'tolerance' 0
            $sw = [Diagnostics.Stopwatch]::StartNew(); $got = ''
            do {
                $got = Get-HmiPixel $script:h $s.x $s.y
                $have = @($got -split '\s+' | Where-Object { $_ } | ForEach-Object { [Convert]::ToInt32($_, 16) })
                $ok = $have.Count -eq 4
                for ($i = 0; $ok -and $i -lt 4; $i++) { if ([math]::Abs($have[$i] - $want[$i]) -gt $tol) { $ok = $false } }
                if ($ok) { break }
                Start-Sleep -Milliseconds 200
            } while ($sw.ElapsedMilliseconds -lt (Get-Prop $s 'withinMs' 1000))
            $detail = "read $got"
        }
    }
    return [pscustomobject]@{ Ok = $ok; Detail = $detail }
}

$results = New-Object Collections.Generic.List[object]
function Add-Result([string]$phase, [string]$what, [string]$status, [string]$detail) {
    $results.Add([pscustomobject]@{ Phase = $phase; What = $what; Status = $status; Detail = $detail })
    $line = '{0,-4}  {1,-8} {2}' -f $status, $phase, $what
    if ($detail) { $line += "  -- $detail" }
    Write-Host $line
}

# ---------------------------------------------------------------- read and check the test file

$testPath = (Resolve-Path $TestFile).Path
try { $test = Get-Content -Raw -Encoding UTF8 $testPath | ConvertFrom-Json }
catch { Write-Host "NOT RUN: $TestFile is not valid JSON ($($_.Exception.Message))"; exit 2 }
$problems = @(Get-TestProblems $test)
if ($problems.Count) { Write-Host "NOT RUN: $TestFile has problems:"; $problems | ForEach-Object { Write-Host "  $_" }; exit 2 }

$script:app = [string]$test.app
$script:ready = [string](Get-Prop $test 'ready' "$($test.app): ready")
$readySec = [int](Get-Prop $test 'readyTimeoutSec' 20)
$plc = Get-Prop $test 'plc' $null
$script:plcIp = [string](Get-Prop $plc 'ip' '')
$script:plcPort = [int](Get-Prop $plc 'port' 502)
$script:plcUnit = [int](Get-Prop $plc 'unit' 1)
$watch = @()
if (Test-HasProp $test 'watch') {
    $watch = @($test.watch.PSObject.Properties | ForEach-Object {
        [pscustomobject]@{ Name = $_.Name; Want = $(if ($null -eq $_.Value) { $null } else { ConvertTo-PlcWord ([int]$_.Value) }); Start = $null }
    })
}
function Format-Watch { return (($watch | ForEach-Object { if ($null -eq $_.Want) { "$($_.Name)=any" } else { "$($_.Name)=$($_.Want)" } }) -join ' ') }
$steps = @(Get-Prop $test 'steps' @())
$cleanup = @(Get-Prop $test 'cleanup' @())
$usesPlc = $script:plcIp -ne ''
$src = if ($Source) { $Source } else { Join-Path $repo $test.source }

Write-Host "test     $($test.name)"
Write-Host "file     $testPath"
Write-Host "program  $src"
try {
    $build = Build-Program $src
    $inject = Build-Program (Join-Path $repo 'tools\inject\hk_inject.c')
} catch { Write-Host "NOT RUN: build failed: $($_.Exception.Message)"; exit 2 }

if ($DryRun) {
    Write-Host "app      '$($script:app)' (must be APP= in the unit's launcher), ready line '$($script:ready)' within $readySec s"
    if ($usesPlc) { Write-Host "plc      $($script:plcIp):$($script:plcPort) unit $($script:plcUnit), read from the PC only" }
    if ($watch.Count) { Write-Host "watch    $(Format-Watch)  (checked before the run, and must be the same after it)" }
    for ($i = 0; $i -lt $steps.Count; $i++) { Write-Host ('step {0,2}  {1}' -f ($i + 1), (Format-Step $steps[$i])) }
    for ($i = 0; $i -lt $cleanup.Count; $i++) { Write-Host ('clean {0,2} {1}' -f ($i + 1), (Format-Step $cleanup[$i])) }
    Write-Host 'DRY RUN: the test file is valid and both programs build; the unit was not contacted.'
    exit 0
}

# ---------------------------------------------------------------- preconditions: nothing changes until all hold

if (-not $Hmi) { Write-Host 'NOT RUN: give -Hmi <address> or set $env:SAMKOON_HMI_IP'; exit 2 }
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$script:outDir = if ($OutDir) { $OutDir } else { Join-Path $repo ("tests\out\{0}-{1}" -f [IO.Path]::GetFileNameWithoutExtension($testPath), $stamp) }

$script:h = Connect-Hmi $Hmi
if (-not $script:h) { Write-Host "NOT RUN: no telnet answer from $Hmi"; exit 2 }

function Stop-NotRun([string]$why) { Write-Host "NOT RUN: $why"; Write-Host 'Nothing on the unit or the PLC was changed.'; Close-Hmi $script:h; exit 2 }

$cfg = @{}
$raw = Invoke-Hmi $script:h "grep -E '^(APP|ARGS|APP_DIR|LOG)=' /samkoon/samkoonhmi_launch.sh"
foreach ($line in $raw -split "`n") {
    if ($line -match '^(APP|ARGS|APP_DIR|LOG)=(?:"([^"]*)"|''([^'']*)''|(\S*))') { $cfg[$Matches[1]] = "$($Matches[2])$($Matches[3])$($Matches[4])" }
}
if (-not $cfg['APP']) { Stop-NotRun 'no launcher override (/samkoon/samkoonhmi_launch.sh with APP=) on the unit; install it first (docs/launcher.md)' }
if ($cfg['APP'] -cne $script:app) { Stop-NotRun "the launcher runs '$($cfg['APP'])', the test is for '$($script:app)'. The harness does not change the launcher." }
$dir = $cfg['APP_DIR']
$script:log = ([string]$cfg['LOG']).Replace('${APP}', $script:app).Replace('$APP', $script:app)
foreach ($v in $dir, $script:log) { if ($v -notmatch '^/[A-Za-z0-9_./-]+$') { Stop-NotRun "cannot use the launcher's APP_DIR / LOG ('$dir', '$($script:log)')" } }
$appPath = "$dir/$($script:app)"
Write-Host "unit     $Hmi runs $appPath $($cfg['ARGS']), log $($script:log)"

if ($usesPlc) {
    $args1 = [string]$cfg['ARGS']
    if ($args1 -match '--tcp\s+(\S+)') {
        $target = $Matches[1]; if ($target -notmatch ':\d+$') { $target += ':502' }
        if ($target -ne "$($script:plcIp):$($script:plcPort)") { Stop-NotRun "the program talks to $target, the test reads $($script:plcIp):$($script:plcPort)" }
    } else { Stop-NotRun "the program does not talk to a PLC over TCP (ARGS: '$args1'), so the PLC reads would not test it" }
}

# Invoke-Hmi appends 2>&1 to the command, which undoes a 2>/dev/null on the same command:
# "ls ... 2>/dev/null" returned its "No such file" lines and the first live run stopped here
# on files that did not exist. [ -e ] writes nothing to stderr.
$left = Invoke-Hmi $script:h ('for f in ' + "$appPath.harness-orig $appPath.new" + '; do [ -e "$f" ] && echo "$f"; done')
if ($left) { Stop-NotRun "left over from an earlier run or deploy: $left. If $appPath.harness-orig exists, it is the original program: mv it back to $appPath, then killall $($script:app)." }
$origMd5 = ((Invoke-Hmi $script:h "md5sum $appPath") -split '\s+')[0]
if ($origMd5 -notmatch '^[0-9a-f]{32}$') { Stop-NotRun "cannot read $appPath ($origMd5)" }
$free = Invoke-Hmi $script:h "df -k $dir | tail -1"
$freeKb = [long](($free -split '\s+')[3])
if ($freeKb -lt [math]::Ceiling($build.Bytes / 1024) + 512) { Stop-NotRun "only $freeKb KB free in $dir" }

if ($watch.Count) {
    $bad = @()
    foreach ($w in $watch) {
        try { $w.Start = Read-PlcValue $w.Name } catch { Stop-NotRun "the PLC at $($script:plcIp):$($script:plcPort) did not answer a read of $($w.Name): $($_.Exception.Message)" }
        if ($null -ne $w.Want -and $w.Start -ne $w.Want) { $bad += "$($w.Name) = $($w.Start) (the test needs $($w.Want))" }
    }
    if ($bad.Count) { Stop-NotRun "the PLC does not hold the start values the test and its cleanup assume: $($bad -join ', ')" }
    Write-Host "plc      at the start: $(($watch | ForEach-Object { "$($_.Name)=$($_.Start)" }) -join ' ')"
}

$remoteInject = ((Invoke-Hmi $script:h 'md5sum /tmp/hk_inject 2>/dev/null') -split '\s+')[0]
if ($remoteInject -ne $inject.Md5) {
    $r = Push-HmiFile $script:h $inject.Path /tmp/hk_inject -Executable
    if (-not $r.Match) { Invoke-Hmi $script:h 'rm -f /tmp/hk_inject' | Out-Null; Stop-NotRun 'could not copy hk_inject to /tmp' }
}
$r = Push-HmiFile $script:h $build.Path "$appPath.new" -Executable
if (-not $r.Match) { Invoke-Hmi $script:h "rm -f $appPath.new" | Out-Null; Stop-NotRun "could not copy the build to $appPath.new (md5 $($r.Remote) vs $($r.Local))" }

# ---------------------------------------------------------------- the run

[void](New-Item -ItemType Directory -Force $script:outDir)
$script:injected = 0
$script:wasCut = $false
$exitCode = 0
$appPid = 0
try {
    $script:startOffset = Get-LogSize
    $script:mark = $script:startOffset
    $sw = Invoke-HmiRc "cd $dir && mv $($script:app) $($script:app).harness-orig && mv $($script:app).new $($script:app) && echo SWAPPED; killall $($script:app)"
    if ($sw.Out -notmatch 'SWAPPED') { throw "swapping the program failed: $($sw.Out)" }
    Write-Host "deployed $($build.Md5) over $origMd5; waiting for '$($script:ready)'"

    $rd = Wait-Ready $script:startOffset $readySec
    if ($rd.Ok) {
        $appPid = $rd.AppPid
        Add-Result 'start' "ready in $([math]::Round($rd.Sec, 1)) s, pid $appPid" 'PASS' ''
        $failed = $false
        for ($i = 0; $i -lt $steps.Count; $i++) {
            $what = '{0,2} {1}' -f ($i + 1), (Format-Step $steps[$i])
            if ($failed) { Add-Result 'step' $what 'SKIP' ''; continue }
            $res = Invoke-Step $steps[$i]
            Add-Result 'step' $what $(if ($res.Ok) { 'PASS' } else { 'FAIL' }) $res.Detail
            if (-not $res.Ok) { $failed = $true }
        }
        $nowPid = Get-AppPid
        Add-Result 'check' 'the program ran the whole test without a restart' $(if ($nowPid -eq $appPid) { 'PASS' } else { 'FAIL' }) $(if ($nowPid -ne $appPid) { "pid $appPid at the start, now $nowPid" } else { '' })
        for ($i = 0; $i -lt $cleanup.Count; $i++) {
            $res = Invoke-Step $cleanup[$i]
            Add-Result 'cleanup' ('{0,2} {1}' -f ($i + 1), (Format-Step $cleanup[$i])) $(if ($res.Ok) { 'PASS' } else { 'FAIL' }) $res.Detail
        }
    } else {
        Add-Result 'start' "no '$($script:ready)' within $readySec s" 'FAIL' "the log ends: $(Get-LastLines $rd.Text 6)"
    }

    if ($watch.Count) {
        $bad = @()
        foreach ($w in $watch) {
            try { $v = Read-PlcValue $w.Name; if ($v -ne $w.Start) { $bad += "$($w.Name) = $v, was $($w.Start)" } }
            catch { $bad += "$($w.Name): $($_.Exception.Message)" }
        }
        Add-Result 'check' 'watched PLC addresses back to their start values' $(if ($bad.Count) { 'FAIL' } else { 'PASS' }) $(if ($bad.Count) { "PUT BACK BY HAND: $($bad -join '; ')" } else { '' })
    }
    $logText = Get-LogSince $script:startOffset
    $downs = ([regex]::Matches($logText, '(?m)^down \d+ \d+')).Count
    if ($downs -gt $script:injected) { Write-Host "WARN  the program logged $downs touches and the harness made $($script:injected): someone may have used the panel" }
    Set-Content -Encoding UTF8 (Join-Path $script:outDir 'app.log') $logText
} catch {
    Add-Result 'harness' 'run' 'FAIL' $_.Exception.Message
} finally {
    # Put the original back, whatever happened above.
    try {
        if (-not $script:h -or -not $script:h.Client.Connected) { $script:h = Connect-Hmi $Hmi }
        if ($script:wasCut) { Invoke-Hmi $script:h "arp -d $($script:plcIp)" | Out-Null }   # a failed run may end inside a cut
        $from = Get-LogSize
        $rs = Invoke-HmiRc "cd $dir && if [ -f $($script:app).harness-orig ]; then mv $($script:app).harness-orig $($script:app) && echo RESTORED; fi; rm -f $($script:app).new; killall $($script:app)"
        $md5 = ((Invoke-Hmi $script:h "md5sum $appPath") -split '\s+')[0]
        $back = Wait-Ready $from $readySec
        if ($md5 -eq $origMd5) {
            Add-Result 'restore' "original program back (md5 $origMd5)" 'PASS' $(if ($back.Ok) { "ready, pid $($back.AppPid)" } else { "no '$($script:ready)' within $readySec s: look at the unit" })
        } else {
            Add-Result 'restore' 'original program back' 'FAIL' "$appPath has md5 $md5, the original was $origMd5 ($($rs.Out))"
            $exitCode = 3
        }
        Invoke-Hmi $script:h 'rm -f /tmp/hk_inject' | Out-Null
        Close-Hmi $script:h
    } catch {
        Add-Result 'restore' 'original program back' 'FAIL' "$($_.Exception.Message). The original should be at $appPath.harness-orig: mv it to $appPath, then killall $($script:app)."
        $exitCode = 3
    }
}

# ---------------------------------------------------------------- the report

$failures = @($results | Where-Object { $_.Status -eq 'FAIL' }).Count
if ($exitCode -eq 0 -and $failures) { $exitCode = 1 }
$verdict = switch ($exitCode) { 0 { 'PASS' } 1 { 'FAIL' } default { 'FAIL, AND THE UNIT WAS NOT PUT BACK' } }
[pscustomobject]@{
    test = $test.name; file = $testPath; program = $src; md5 = $build.Md5; original = $origMd5
    started = $stamp; result = $verdict; injectedTouches = $script:injected; results = $results
} | ConvertTo-Json -Depth 5 | Set-Content -Encoding UTF8 (Join-Path $script:outDir 'report.json')
Write-Host "RESULT   $verdict ($failures failed of $($results.Count)); report in $($script:outDir)"
exit $exitCode
