param([switch]$Bench, [switch]$EraseAll, [string]$Build, [string]$Toolchain)

$dkLib = Join-Path $PSScriptRoot 'dk.ps1'
if (-not (Test-Path $dkLib)) { throw "Missing $dkLib" }
. $dkLib

function Invoke-Step([string]$Exe, [string[]]$ArgList) {
    if ($Exe -eq 'nrfjprog') { & nrfjprog @ArgList } else { Invoke-Nrfutil $Exe $ArgList }
    if ($LASTEXITCODE -ne 0) { throw "$(Split-Path -Leaf $Exe) $($ArgList[0]) $($ArgList[1]) failed with exit $LASTEXITCODE" }
}

if ($Build) {
    $domains = Join-Path $Build 'domains.yaml'
    $app = 'firmware'
    if (Test-Path $domains) {
        $hit = Select-String -Path $domains -Pattern '^default:\s*(\S+)' | Select-Object -First 1
        if ($hit) { $app = $hit.Matches[0].Groups[1].Value }
    }
    $hex = Join-Path $Build 'merged.hex'
    $config = Join-Path $Build "$app\zephyr\.config"
    $hint = "Build $Build first."
} else {
    $export = if ($env:HS_EXPORT) { $env:HS_EXPORT } else { 'C:\ncs\tmp\lx' }
    $hex = Join-Path $export 'app\merged.hex'
    $config = Join-Path $export 'app\.config'
    $hint = 'Run .\ci\linux.ps1 build first.'
}
foreach ($f in @($hex, $config)) { if (-not (Test-Path $f)) { throw "No $f. $hint" } }
$isBench = -not (Select-String -Path $config -Pattern '^# CONFIG_BENCH_HOOKS is not set$' -Quiet)
if ($isBench -and -not $Bench) { throw "$hex is a bench image. Build the device image with -p always, or pass -Bench." }

$nrfutil = Find-Nrfutil $Toolchain
if (-not $nrfutil -and -not (Get-Command nrfjprog -ErrorAction SilentlyContinue)) {
    throw 'Neither nrfutil (in an nRF Connect toolchain under C:\ncs\toolchains or HS_NCS_ROOT) nor nrfjprog was found.'
}
$tool = if ($nrfutil) { 'nrfutil' } else { 'nrfjprog' }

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
