param([string]$Repo)
$ErrorActionPreference = 'Continue'
$work = 'C:\ncs\tmp\bt'
if (Test-Path $work) { Remove-Item -Recurse -Force $work }
New-Item -ItemType Directory $work | Out-Null
Copy-Item -Recurse (Join-Path $Repo 'firmware') "$work\firmware"
Remove-Item -Recurse -Force "$work\firmware\build" -ErrorAction SilentlyContinue
. C:\ncs\tmp\env.ps1
$out = "$work\b"
function Time-Build($name, [string[]]$extra) {
    $t = Measure-Command { & west build -b nrf52840dk/nrf52840 "$work\firmware" -d $out @extra *> "$work\$name.log" }
    "{0},{1:N1},{2}" -f $name, $t.TotalSeconds, $LASTEXITCODE
}
foreach ($i in 1..3) { Time-Build "clean$i" @('-p', 'always') }
Time-Build 'noop' @()
(Get-Item "$work\firmware\src\ui\led.c").LastWriteTime = Get-Date
Time-Build 'one_file' @()
Time-Build 'noop2' @()
$cache = Select-String -Path "$out\firmware\CMakeCache.txt" -Pattern 'CCACHE|ccache' | Select-Object -First 2
"ccache: $($cache.Line -join ' | ')"
$m = Select-String -Path "$work\clean3.log" -Pattern '^\s+(FLASH|RAM):'
$m.Line
