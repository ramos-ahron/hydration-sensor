param([switch]$Bench)

Get-Command nrfjprog -ErrorAction Stop | Out-Null
$export = if ($env:HS_EXPORT) { $env:HS_EXPORT } else { 'C:\ncs\tmp\lx' }
$hex = Join-Path $export 'app\merged.hex'
$config = Join-Path $export 'app\.config'
if (-not (Test-Path $hex) -or -not (Test-Path $config)) { throw "No image at $hex. Run .\ci\linux.ps1 build first." }
$isBench = -not (Select-String -Path $config -Pattern '^# CONFIG_BENCH_HOOKS is not set$' -Quiet)
if ($isBench -and -not $Bench) { throw "$hex is a bench image. Run .\ci\linux.ps1 build -p always for the device image, or pass -Bench." }
$serial = $env:HS_DK_SERIAL
if (-not $serial) {
    $ids = @(& nrfjprog --ids | Where-Object { $_ -match '^\d+$' })
    if ($ids.Count -eq 0) { throw 'No DK found by nrfjprog --ids. Connect the DK, or set HS_DK_SERIAL.' }
    if ($ids.Count -gt 1) { throw ("More than one DK is connected ({0}). Set HS_DK_SERIAL." -f ($ids -join ', ')) }
    $serial = $ids[0]
}
$kind = if ($isBench) { 'bench' } else { 'device' }
Write-Host ("Flashing the {0} image {1} (built {2:yyyy-MM-dd HH:mm:ss}) to DK {3}" -f $kind, $hex, (Get-Item $hex).LastWriteTime, $serial)
& nrfjprog --program $hex --sectorerase --verify -s $serial
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& nrfjprog --pinreset -s $serial
exit $LASTEXITCODE
