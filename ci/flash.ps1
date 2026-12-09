param([switch]$Bench, [switch]$EraseAll)

function Find-Nrfutil {
    $root = if ($env:HS_NCS_ROOT) { $env:HS_NCS_ROOT } else { 'C:\ncs' }
    $exe = Get-ChildItem (Join-Path $root 'toolchains\*\nrfutil\bin\nrfutil.exe') -ErrorAction SilentlyContinue |
        Sort-Object FullName | Select-Object -First 1
    if (-not $exe) { return $null }
    return $exe.FullName
}

function Get-DkSerials([string]$Nrfutil) {
    if ($Nrfutil) {
        $lines = @(& $Nrfutil device list --json 2>&1)
        if ($LASTEXITCODE -ne 0) {
            $tail = ($lines | Select-Object -Last 3 | ForEach-Object { "$_" }) -join ' '
            throw "nrfutil device list failed (exit $LASTEXITCODE): $tail"
        }
        $info = $lines | Where-Object { "$_" -match '^\{.*"type":"info"' } | ForEach-Object { "$_" | ConvertFrom-Json }
        return @($info.data.devices | Where-Object { $_.traits.jlink -and $_.devkit.boardVersion -eq 'PCA10056' } |
            ForEach-Object { $_.serialNumber.TrimStart('0') })
    }
    return @(& nrfjprog --ids 2>$null | Where-Object { $_ -match '^\d+$' })
}

function Invoke-Step([string]$Exe, [string[]]$ArgList) {
    & $Exe @ArgList
    if ($LASTEXITCODE -ne 0) { throw "$Exe $($ArgList[0]) $($ArgList[1]) failed with exit $LASTEXITCODE" }
}

$export = if ($env:HS_EXPORT) { $env:HS_EXPORT } else { 'C:\ncs\tmp\lx' }
$hex = Join-Path $export 'app\merged.hex'
$config = Join-Path $export 'app\.config'
if (-not (Test-Path $hex) -or -not (Test-Path $config)) { throw "No image at $hex. Run .\ci\linux.ps1 build first." }
$isBench = -not (Select-String -Path $config -Pattern '^# CONFIG_BENCH_HOOKS is not set$' -Quiet)
if ($isBench -and -not $Bench) { throw "$hex is a bench image. Run .\ci\linux.ps1 build -p always for the device image, or pass -Bench." }

$nrfutil = Find-Nrfutil
if (-not $nrfutil -and -not (Get-Command nrfjprog -ErrorAction SilentlyContinue)) {
    throw 'Neither nrfutil (in an nRF Connect toolchain under C:\ncs\toolchains or HS_NCS_ROOT) nor nrfjprog was found.'
}
$tool = if ($nrfutil) { 'nrfutil' } else { 'nrfjprog' }

$oldHome = $env:NRFUTIL_HOME
try {
    if ($nrfutil) { $env:NRFUTIL_HOME = Join-Path (Split-Path (Split-Path $nrfutil)) 'home' }
    $serial = $env:HS_DK_SERIAL
    if (-not $serial) {
        $ids = @(Get-DkSerials $nrfutil)
        if ($ids.Count -eq 0) { throw "No nRF52840 DK found by $tool. Connect the DK, or set HS_DK_SERIAL." }
        if ($ids.Count -gt 1) { throw ("More than one DK is connected ({0}). Set HS_DK_SERIAL." -f ($ids -join ', ')) }
        $serial = $ids[0]
    }

    $kind = if ($isBench) { 'bench' } else { 'device' }
    $erase = if ($EraseAll) { 'a full erase: the Log and the bonds are deleted' } else { 'a sector erase: the Log and the bonds stay' }
    Write-Host ("Flashing the {0} image {1} (built {2:yyyy-MM-dd HH:mm:ss}) to DK {3} with {4}, after {5}" -f $kind, $hex, (Get-Item $hex).LastWriteTime, $serial, $tool, $erase)
    if ($nrfutil) {
        $mode = if ($EraseAll) { 'ERASE_ALL' } else { 'ERASE_RANGES_TOUCHED_BY_FIRMWARE' }
        Invoke-Step $nrfutil @('device', 'program', '--firmware', $hex, '--serial-number', $serial, '--options', "chip_erase_mode=$mode,verify=VERIFY_READ")
        Invoke-Step $nrfutil @('device', 'pinreset-enable', '--serial-number', $serial)
        Invoke-Step $nrfutil @('device', 'reset', '--reset-kind', 'RESET_PIN', '--serial-number', $serial)
    } else {
        $eraseArg = if ($EraseAll) { '--chiperase' } else { '--sectorerase' }
        Invoke-Step 'nrfjprog' @('--program', $hex, $eraseArg, '--verify', '-s', $serial)
        Invoke-Step 'nrfjprog' @('--pinresetenable', '-s', $serial)
        Invoke-Step 'nrfjprog' @('--pinreset', '-s', $serial)
    }
} finally {
    $env:NRFUTIL_HOME = $oldHome
}
