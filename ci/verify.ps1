[CmdletBinding()]
param(
    [string]$Source = '',
    [string]$Work = $env:HS_WORK,
    [string[]]$Scenario = @(),
    [string[]]$AppArgs = @(),
    [switch]$NoApp,
    [switch]$PreBuild,
    [switch]$BuildOnly,
    [switch]$NoTests,
    [switch]$NoFormat,
    [switch]$FlashApp,
    [switch]$RetryFlashTimeout,
    [switch]$SelfTest,
    [double]$SilenceMinutes = 15,
    [string]$DkSerial = $env:HS_DK_SERIAL,
    [string]$DkPort = $env:HS_DK_PORT,
    [string]$NcsRoot = $(if ($env:HS_NCS_ROOT) { $env:HS_NCS_ROOT } else { 'C:\ncs' }),
    [string]$Ncs = $env:HS_NCS,
    [string]$Toolchain = $env:HS_TOOLCHAIN,
    [string]$ClangFormat = $env:HS_CLANG_FORMAT
)

$ErrorActionPreference = 'Continue'
$CiDir = $PSScriptRoot
$dkLib = Join-Path $CiDir 'dk.ps1'
if (-not (Test-Path $dkLib)) { throw "Missing $dkLib" }
. $dkLib
$Board = 'nrf52840dk/nrf52840'
$ShellUartInterface = 'MI_00'
$results = New-Object System.Collections.Generic.List[object]
$failed = $false

function Add-Result([string]$Step, [string]$Status, [string]$Detail, [double]$Seconds) {
    $results.Add([pscustomobject]@{ step = $Step; status = $Status; detail = $Detail; seconds = [math]::Round($Seconds) })
    if ($Status -eq 'FAIL' -or $Status -eq 'HUNG') { $script:failed = $true }
    Write-Host ("[{0}] {1}: {2}" -f $Status, $Step, $Detail)
}

function Get-Tail([string]$Path, [int]$Lines) {
    $text = @()
    foreach ($f in @($Path, "$Path.err")) {
        if ((Test-Path $f) -and (Get-Item $f).Length -gt 0) { $text += Get-Content $f -Tail $Lines }
    }
    return ($text -join "`n")
}

function Get-PinnedValue([string]$File, [string]$Pattern) {
    if (-not (Test-Path $File)) { return $null }
    $hit = Select-String -Path $File -Pattern $Pattern | Select-Object -First 1
    if ($hit) { return $hit.Matches[0].Groups[1].Value }
    return $null
}

function Find-Toolchain([string]$Root, [string]$Version) {
    $index = Join-Path $Root 'toolchains\toolchains.json'
    if (-not $Version -or -not (Test-Path $index)) { return $null }
    $doc = Get-Content $index -Raw | ConvertFrom-Json
    foreach ($entry in @($doc)) {
        foreach ($t in @($entry.toolchains)) {
            if (@($t.ncs_versions) -contains $Version) {
                return Join-Path $Root ('toolchains\' + $t.identifier.bundle_id)
            }
        }
    }
    return $null
}

function Select-DkPort([object[]]$Ports, [string]$Serial) {
    foreach ($p in $Ports) {
        $isShell = $p.InstanceId -match ('&' + $ShellUartInterface + '\\')
        $ofDk = $p.Parent -match ('\\0*' + [regex]::Escape($Serial) + '$')
        if ($isShell -and $ofDk -and $p.Name -match '\((COM\d+)\)') { return $Matches[1] }
    }
    return $null
}

function Find-DkPort([string]$Serial) {
    $ports = @(Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue |
        Where-Object { $_.FriendlyName -match 'JLink CDC UART Port' } |
        ForEach-Object {
            $parent = (Get-PnpDeviceProperty -InstanceId $_.InstanceId -KeyName DEVPKEY_Device_Parent).Data
            [pscustomobject]@{ Name = $_.FriendlyName; InstanceId = $_.InstanceId; Parent = $parent }
        })
    return Select-DkPort $ports $Serial
}

function Set-ToolchainEnv {
    $json = Get-Content (Join-Path $Toolchain 'environment.json') -Raw | ConvertFrom-Json
    foreach ($e in $json.env_vars) {
        if ($e.type -eq 'string') {
            $value = $e.value
        } else {
            $value = ($e.values | ForEach-Object { Join-Path $Toolchain $_ }) -join ';'
        }
        if ($e.existing_value_treatment -eq 'prepend_to') {
            $old = [Environment]::GetEnvironmentVariable($e.key, 'Process')
            if ($old) { $value = "$value;$old" }
        }
        Set-Item -Path "env:$($e.key)" -Value $value
    }
    $env:PYTHONHOME = Join-Path $Toolchain 'opt\bin'
}

function Invoke-Watched([string]$Exe, [string[]]$ArgList, [string]$Log) {
    Remove-Item $Log, "$Log.err" -ErrorAction SilentlyContinue
    $p = Start-Process -FilePath $Exe -ArgumentList $ArgList -WorkingDirectory $Ncs -NoNewWindow `
        -RedirectStandardOutput $Log -RedirectStandardError "$Log.err" -PassThru
    $null = $p.Handle
    $lastSize = -1
    $lastChange = Get-Date
    while (-not $p.HasExited) {
        Start-Sleep -Seconds 15
        $size = 0
        foreach ($f in @($Log, "$Log.err")) { if (Test-Path $f) { $size += (Get-Item $f).Length } }
        if ($size -ne $lastSize) {
            $lastSize = $size
            $lastChange = Get-Date
        } elseif (((Get-Date) - $lastChange).TotalMinutes -ge $SilenceMinutes) {
            & taskkill /T /F /PID $p.Id | Out-Null
            return -1
        }
    }
    $p.WaitForExit()
    return $p.ExitCode
}

function Read-Twister([string]$Out) {
    $file = Join-Path $Out 'twister.json'
    if (-not (Test-Path $file)) { return $null }
    $json = Get-Content $file -Raw | ConvertFrom-Json
    $rows = @()
    foreach ($s in $json.testsuites) {
        $cases = @($s.testcases)
        $passed = @($cases | Where-Object { $_.status -eq 'passed' }).Count
        $rows += [pscustomobject]@{
            name = ($s.name -split '/')[-1]
            status = $s.status
            reason = $s.reason
            passed = $passed
            total = $cases.Count
        }
    }
    return $rows
}

function Invoke-Twister([string]$Step, [string]$Out, [string[]]$Scenarios, [bool]$OnlyBuild) {
    $west = (Get-Command west).Source
    $argList = @('twister', '-T', "$copy/tests", '-p', $Board, '-O', $Out, '--inline-logs')
    foreach ($s in $Scenarios) { $argList += @('-s', $s) }
    if ($OnlyBuild) {
        $argList += '--build-only'
    } else {
        $argList += @('--device-testing', '--device-serial', $DkPort, "--west-flash=--dev-id=$DkSerial,--pinreset")
    }
    Remove-Item $Out -Recurse -Force -ErrorAction SilentlyContinue
    $log = "$Out.log"
    $start = Get-Date
    $code = Invoke-Watched $west $argList $log
    $secs = ((Get-Date) - $start).TotalSeconds
    if ($code -eq -1) {
        Add-Result $Step 'HUNG' "no output for $SilenceMinutes min, stopped. Log: $log" $secs
        return $null
    }
    $rows = Read-Twister $Out
    if ($null -eq $rows) {
        Add-Result $Step 'FAIL' ("twister exit $code, no twister.json. Log tail:`n" + (Get-Tail $log 20)) $secs
        return $null
    }
    if (@($rows).Count -eq 0) {
        Add-Result $Step 'FAIL' ("twister exit $code, no suite matched. Log tail:`n" + (Get-Tail $log 10)) $secs
        return $null
    }
    $ok = if ($OnlyBuild) { @('passed', 'built', 'not run') } else { @('passed') }
    $bad = @($rows | Where-Object { $ok -notcontains $_.status -and $_.status -ne 'filtered' -and $_.status -ne 'skipped' })
    $cases = ($rows | Measure-Object -Property passed -Sum).Sum
    $total = ($rows | Measure-Object -Property total -Sum).Sum
    $suites = ($rows | ForEach-Object { "{0} {1}/{2} {3}" -f $_.name, $_.passed, $_.total, $_.status }) -join '; '
    if ($OnlyBuild) {
        $built = ($rows | ForEach-Object { "{0} ({1} cases)" -f $_.name, $_.total }) -join '; '
        $detail = "{0} suites built. {1}" -f @($rows).Count, $built
    } else {
        $detail = "{0}/{1} cases in {2} suites. {3}" -f $cases, $total, @($rows).Count, $suites
    }
    if ($code -ne 0 -or $bad.Count -gt 0) {
        $reasons = ($bad | ForEach-Object { "$($_.name): $($_.reason)" }) -join '; '
        Add-Result $Step 'FAIL' "$detail. Failed: $reasons" $secs
    } else {
        Add-Result $Step 'PASS' $detail $secs
    }
    return $bad
}

function Invoke-RepoScript([string]$Step, [string]$Script, [string[]]$ScriptArgs) {
    $start = Get-Date
    $python = (Get-Command python).Source
    Push-Location $repo
    try {
        $out = & $python (Join-Path $repo $Script) @ScriptArgs 2>&1
        $code = $LASTEXITCODE
    } finally {
        Pop-Location
    }
    $secs = ((Get-Date) - $start).TotalSeconds
    $text = ($out | ForEach-Object { "$_" }) -join "`n"
    if ($code -ne 0) {
        Add-Result $Step 'FAIL' ("exit {0}:`n{1}" -f $code, $text) $secs
    } else {
        Add-Result $Step 'PASS' (($out | Select-Object -Last 1) -join '') $secs
    }
}

function Repair-DuplicateEnv {
    $all = [Environment]::GetEnvironmentVariables('Process')
    $groups = $all.Keys | Group-Object -Property { $_.ToUpperInvariant() } | Where-Object Count -gt 1
    foreach ($g in $groups) {
        $values = @($g.Group | ForEach-Object { $all[$_] })
        $keep = @($values | Where-Object { $_ -match '^[A-Za-z]:[\\/]' } | Select-Object -First 1)
        $value = if ($keep.Count -gt 0) { $keep[0] } else { $values[0] }
        foreach ($n in $g.Group) { [Environment]::SetEnvironmentVariable($n, $null, 'Process') }
        [Environment]::SetEnvironmentVariable($g.Name, $value, 'Process')
    }
}

function Assert-Equal($Actual, $Expected, [string]$What) {
    if ("$Actual" -ne "$Expected") { throw "selftest: $What is '$Actual', want '$Expected'" }
}

function Invoke-SelfTest {
    $tmp = Join-Path ([IO.Path]::GetTempPath()) ('verify-selftest-' + [guid]::NewGuid())
    New-Item -ItemType Directory -Force (Join-Path $tmp 'toolchains') | Out-Null
    try {
        $index = '[{"toolchains":[{"identifier":{"bundle_id":"aaa"},"ncs_versions":["v3.1.0"]},' +
            '{"identifier":{"bundle_id":"bbb"},"ncs_versions":["v3.2.4","v3.2.3"]}]}]'
        [IO.File]::WriteAllText((Join-Path $tmp 'toolchains\toolchains.json'), $index)
        Assert-Equal (Find-Toolchain $tmp 'v3.2.4') (Join-Path $tmp 'toolchains\bbb') 'toolchain for v3.2.4'
        Assert-Equal (Find-Toolchain $tmp 'v3.1.0') (Join-Path $tmp 'toolchains\aaa') 'toolchain for v3.1.0'
        Assert-Equal (Find-Toolchain $tmp 'v9.9.9') $null 'toolchain for an unknown version'
        Assert-Equal (Find-Toolchain (Join-Path $tmp 'none') 'v3.2.4') $null 'toolchain without an index'

        $yml = Join-Path $tmp 'build.yml'
        [IO.File]::WriteAllText($yml, "env:`n  NCS_VERSION: v3.2.4`n  BOARD: x`n")
        Assert-Equal (Get-PinnedValue $yml 'NCS_VERSION:\s*(\S+)') 'v3.2.4' 'pinned NCS version'
        Assert-Equal (Get-PinnedValue $yml 'clang-format==([\d.]+)') $null 'missing pin'

        $ports = @(
            [pscustomobject]@{ Name = 'JLink CDC UART Port (COM11)'; InstanceId = 'USB\VID_1366&PID_1061&MI_02\6&1&0002'; Parent = 'USB\VID_1366&PID_1061\001050221418' },
            [pscustomobject]@{ Name = 'JLink CDC UART Port (COM12)'; InstanceId = 'USB\VID_1366&PID_1061&MI_00\6&1&0000'; Parent = 'USB\VID_1366&PID_1061\001050221418' },
            [pscustomobject]@{ Name = 'JLink CDC UART Port (COM20)'; InstanceId = 'USB\VID_1366&PID_1061&MI_00\6&2&0000'; Parent = 'USB\VID_1366&PID_1061\000683000001' }
        )
        Assert-Equal (Select-DkPort $ports '1050221418') 'COM12' 'shell port of the first DK'
        Assert-Equal (Select-DkPort $ports '683000001') 'COM20' 'shell port of the second DK'
        Assert-Equal (Select-DkPort $ports '999') $null 'port of a DK that is not connected'

        $list = @(
            '{"type":"task_begin","data":{"task":{"id":"1"}}}',
            '{"type":"info","data":{"devices":[{"devkit":{"boardVersion":"PCA10056"},"serialNumber":"001050221418","traits":{"jlink":true}},{"devkit":{"boardVersion":"PCA10040"},"serialNumber":"000682000002","traits":{"jlink":true}},{"serialNumber":"000683000001","traits":{"jlink":true}},{"devkit":{"boardVersion":"PCA10056"},"serialNumber":"C0FFEE","traits":{"usb":true}}]}}'
        )
        Assert-Equal ((Select-DkSerials $list) -join ',') '1050221418' 'only J-Link nRF52840 DKs, without leading zeros'
        Assert-Equal ((Select-DkSerials @('{"type":"info","data":{"devices":[]}}')) -join ',') '' 'no DK in the list'
    } finally {
        Remove-Item $tmp -Recurse -Force -ErrorAction SilentlyContinue
    }
    Write-Host 'selftest ok'
}

if ($SelfTest) {
    Invoke-SelfTest
    exit 0
}

Repair-DuplicateEnv
if (-not $Source) {
    $scriptRepo = & git -C $PSScriptRoot rev-parse --show-toplevel 2>$null
    if ($LASTEXITCODE -ne 0 -or -not $scriptRepo) { throw "No -Source, and $PSScriptRoot is not in a git checkout." }
    $Source = Join-Path $scriptRepo.Trim() 'firmware'
}
$Source = (Resolve-Path $Source).Path
$repo = & git -C $Source rev-parse --show-toplevel 2>$null
if ($LASTEXITCODE -eq 0 -and $repo) {
    $repo = $repo.Trim()
    $head = (& git -C $repo rev-parse --short HEAD).Trim()
    $dirty = [bool](& git -C $repo status --porcelain --untracked-files=no -- $Source)
    $ncsVersion = Get-PinnedValue (Join-Path $repo '.github\workflows\build.yml') 'NCS_VERSION:\s*(\S+)'
} else {
    $repo = $null
    $head = '(not a git checkout)'
    $dirty = $false
    $ncsVersion = $null
}
$runDevice = (-not $NoTests) -and (-not $BuildOnly)
$appExport = Join-Path $(if ($env:HS_EXPORT) { $env:HS_EXPORT } else { 'C:\ncs\tmp\lx' }) 'app'

if (-not $NoApp) {
    if (-not (Get-Command docker -ErrorAction SilentlyContinue)) {
        throw 'The app build runs in Docker through ci/linux.ps1, and docker is not on PATH. Start Docker Desktop, or pass -NoApp.'
    }
    $ciRepo = (Resolve-Path (Join-Path $CiDir '..')).Path
    if ($Source -ne (Join-Path $ciRepo 'firmware')) {
        throw "ci/linux.ps1 builds $ciRepo\firmware, not $Source. Run the verify.ps1 of that checkout, or pass -NoApp."
    }
}

if (-not $Ncs) {
    if (-not $ncsVersion) { throw 'Cannot read NCS_VERSION from .github/workflows/build.yml. Pass -Ncs or set HS_NCS.' }
    $Ncs = Join-Path $NcsRoot $ncsVersion
}
if (-not $Toolchain) { $Toolchain = Find-Toolchain $NcsRoot $ncsVersion }
if (-not (Test-Path (Join-Path $Ncs 'zephyr'))) {
    throw "No NCS workspace at $Ncs. Install NCS $ncsVersion under $NcsRoot, or pass -Ncs or set HS_NCS."
}
if (-not $Toolchain -or -not (Test-Path (Join-Path $Toolchain 'environment.json'))) {
    throw "No toolchain for NCS $ncsVersion in $NcsRoot\toolchains\toolchains.json. Pass -Toolchain or set HS_TOOLCHAIN."
}
if (-not $Work) { $Work = Join-Path $NcsRoot 'tmp\v' }
if ($Work.Length -gt 16) {
    Write-Warning "Work folder '$Work' is long. Long paths break Zephyr builds on Windows (MAX_PATH)."
}

if (-not $NoFormat -and -not $ClangFormat) {
    $cf = Get-Command clang-format -ErrorAction SilentlyContinue
    if ($cf) { $ClangFormat = $cf.Source }
}

if ($runDevice -or $FlashApp) {
    if (-not $DkSerial) {
        $ids = @(Get-DkSerials (Find-Nrfutil $Toolchain))
        if ($ids.Count -eq 1) { $DkSerial = $ids[0] }
        if ($ids.Count -gt 1) { throw ("More than one DK is connected ({0}). Pass -DkSerial or set HS_DK_SERIAL." -f ($ids -join ', ')) }
    }
    if (-not $DkSerial) { throw 'No nRF52840 DK found. Connect the DK, or pass -DkSerial or set HS_DK_SERIAL.' }
    if (-not $DkPort -and $runDevice) { $DkPort = Find-DkPort $DkSerial }
    if (-not $DkPort -and $runDevice) { throw "No shell port found for DK $DkSerial. Pass -DkPort or set HS_DK_PORT." }
}

New-Item -ItemType Directory -Force $Work | Out-Null

try {
    $lock = [IO.File]::Open((Join-Path $Work 'verify.lock'), 'OpenOrCreate', 'ReadWrite', 'None')
} catch [IO.IOException] {
    Write-Error "Another verify.ps1 run is using $Work. Wait for it, or pass a different -Work."
    exit 1
}
Remove-Item (Join-Path $Work 'summary.md') -ErrorAction SilentlyContinue

$copy = Join-Path $Work 'firmware'
$dk = if ($DkSerial) { " with DK $DkSerial$(if ($DkPort) { " on $DkPort" })" } else { '' }
Write-Host "Verifying $Source at $head$(if ($dirty) { ' with uncommitted changes' }) in $Work$dk"
Write-Host "NCS $Ncs, toolchain $Toolchain"

$start = Get-Date
& robocopy $Source $copy /MIR /XD build twister-out .venv __pycache__ /NFL /NDL /NJH /NJS /NP | Out-Null
$rc = $LASTEXITCODE
if ($rc -ge 8) {
    Add-Result 'copy' 'FAIL' "robocopy exit $rc" ((Get-Date) - $start).TotalSeconds
} else {
    Add-Result 'copy' 'PASS' "$Source -> $copy" ((Get-Date) - $start).TotalSeconds
}

$userPythonHome = $env:PYTHONHOME
$userPythonPath = $env:PYTHONPATH
Set-ToolchainEnv

if (-not $NoApp -and -not $failed) {
    $powershell = (Get-Command powershell).Source
    $argList = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $CiDir 'linux.ps1'), 'build', '-p', 'always')
    if ($AppArgs.Count -gt 0) { $argList += @('--') + $AppArgs }
    $log = Join-Path $Work 'app-build.log'
    $start = Get-Date
    $code = Invoke-Watched $powershell $argList $log
    $secs = ((Get-Date) - $start).TotalSeconds
    if ($code -eq -1) {
        Add-Result 'app build' 'HUNG' "no output for $SilenceMinutes min, stopped. Log: $log" $secs
    } elseif ($code -ne 0) {
        Add-Result 'app build' 'FAIL' ("exit $code. Log tail:`n" + (Get-Tail $log 25)) $secs
    } else {
        $mem = Select-String -Path $log -Pattern '^\s*(FLASH|RAM):\s+(\d+)\s+B' |
            ForEach-Object { "{0} {1} B" -f $_.Matches[0].Groups[1].Value, $_.Matches[0].Groups[2].Value }
        $warn = @(Select-String -Path $log -Pattern 'warning:' -SimpleMatch).Count
        Add-Result 'app build' 'PASS' ("{0}; {1} compiler warnings" -f (($mem | Select-Object -Unique) -join ', '), $warn) $secs
    }
}

if ($PreBuild -and -not $NoTests -and -not $failed) {
    $null = Invoke-Twister 'suites build-only' (Join-Path $Work 'p') $Scenario $true
}

if (-not $NoTests -and -not $failed) {
    $step = if ($BuildOnly) { 'suites build-only' } else { 'suites on DK' }
    $bad = Invoke-Twister $step (Join-Path $Work 't') $Scenario ([bool]$BuildOnly)
    $flashOnly = $bad -and @($bad | Where-Object { "$($_.reason)" -notmatch 'flash' }).Count -eq 0
    if ($RetryFlashTimeout -and $runDevice -and $flashOnly) {
        $retry = @($bad | ForEach-Object { $_.name })
        $null = Invoke-Twister 'suites retry after flash timeout' (Join-Path $Work 'r') $retry $false
    }
}

$appBuilt = @($results | Where-Object { $_.step -eq 'app build' -and $_.status -eq 'PASS' }).Count -gt 0
if ($repo -and $appBuilt -and $AppArgs.Count -eq 0) {
    Invoke-RepoScript 'size budget' 'firmware\tools\size_budget.py' @($appExport)
} elseif ($repo -and $appBuilt) {
    Add-Result 'size budget' 'SKIP' 'the budget is for the default image; -AppArgs changed it' 0
}
if ($repo) {
    $roots = @(@((Join-Path $Work 'p'), (Join-Path $Work 't'), (Join-Path $Work 'r')) | Where-Object { Test-Path $_ })
    if ($appBuilt) { $roots += @('--symbols', (Join-Path $appExport 'kconfig_symbols.txt')) }
    if ($roots.Count -gt 0) {
        Invoke-RepoScript 'CONFIG_ references' 'firmware\tools\kconfig_refs.py' $roots
    } else {
        Add-Result 'CONFIG_ references' 'SKIP' 'no build folder from this run' 0
    }
}

if (-not $NoFormat -and $repo) {
    Invoke-RepoScript 'comments' 'firmware\tools\comment_ratchet.py' @()
}

if (-not $NoFormat -and -not $repo) {
    Add-Result 'format' 'SKIP' 'not a git checkout; the check runs on git ls-files' 0
} elseif (-not $NoFormat) {
    $start = Get-Date
    $want = Get-PinnedValue (Join-Path $repo '.github\workflows\format.yml') 'clang-format==([\d.]+)'
    if (-not $ClangFormat) {
        Add-Result 'format' 'FAIL' 'clang-format not found. Pass -ClangFormat or set HS_CLANG_FORMAT.' 0
    } else {
        $env:PYTHONHOME = $userPythonHome
        $env:PYTHONPATH = $userPythonPath
        $have = (& $ClangFormat --version) -join ' '
        if ($want -and $have -notmatch [regex]::Escape($want)) {
            Add-Result 'format' 'FAIL' "CI pins clang-format $want, but $ClangFormat is: $have" 0
        } else {
            Push-Location $repo
            try {
                $files = @(& git ls-files '*.c' '*.cpp' '*.h' '*.hpp')
                $out = & $ClangFormat --dry-run --Werror --style=file --fallback-style=none @files 2>&1
                $code = $LASTEXITCODE
            } finally {
                Pop-Location
            }
            $secs = ((Get-Date) - $start).TotalSeconds
            if ($code -ne 0) {
                Add-Result 'format' 'FAIL' ("{0} files, exit {1}:`n{2}" -f $files.Count, $code, (($out | Select-Object -First 20) -join "`n")) $secs
            } else {
                Add-Result 'format' 'PASS' ("{0} files clean with {1}" -f $files.Count, ($have -replace '.*version\s+', '')) $secs
            }
        }
    }
}

if ($FlashApp -and -not $failed) {
    $start = Get-Date
    $oldSerial = $env:HS_DK_SERIAL
    $env:HS_DK_SERIAL = $DkSerial
    $out = New-Object System.Collections.Generic.List[string]
    $failure = $null
    try {
        & (Join-Path $CiDir 'flash.ps1') -Toolchain $Toolchain -Bench:($AppArgs.Count -gt 0) *>&1 |
            ForEach-Object { $out.Add("$_"); Write-Host "$_" }
    } catch {
        $failure = $_.Exception.Message
    } finally {
        $env:HS_DK_SERIAL = $oldSerial
    }
    $secs = ((Get-Date) - $start).TotalSeconds
    $summary = ($out | Where-Object { $_ -match '^Flashing ' } | Select-Object -First 1) -replace '^Flashing ', ''
    if (-not $summary) { $summary = Join-Path $appExport 'merged.hex' }
    if ($failure) {
        Add-Result 'flash app' 'FAIL' ("ci/flash.ps1: {0}`n{1}" -f $failure, (($out | Select-Object -Last 10) -join "`n")) $secs
    } else {
        Add-Result 'flash app' 'PASS' "ci/flash.ps1: $summary" $secs
    }
}

$verdict = if ($failed) { 'FAIL' } else { 'PASS' }
$md = @("# verify.ps1: $verdict", '', "Source: $Source at $head$(if ($dirty) { ' (uncommitted changes)' })", '',
    '| Step | Status | Seconds | Detail |', '|---|---|---|---|')
foreach ($r in $results) {
    $md += "| $($r.step) | $($r.status) | $($r.seconds) | $(($r.detail -replace "`r?`n", '<br>') -replace '\|', '\|') |"
}
[IO.File]::WriteAllText((Join-Path $Work 'summary.md'), ($md -join "`n") + "`n")
Write-Host ''
Write-Host ($md -join "`n")
if ($failed) { exit 1 } else { exit 0 }
