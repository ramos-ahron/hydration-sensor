$ErrorActionPreference = 'Continue'
. C:\ncs\tmp\env.ps1
$b = 'C:\ncs\tmp\bt\b'
$hex = "$b\merged.hex"
$sn = if ($env:HS_DK_SERIAL) { $env:HS_DK_SERIAL } else { '1050221418' }
"hex bytes: $((Get-Item $hex).Length)"
foreach ($i in 1..3) {
    $t = Measure-Command { & west flash -d $b --dev-id $sn *> "C:\ncs\tmp\bt\wflash$i.log" }
    "west_flash$i,{0:N1},{1}" -f $t.TotalSeconds, $LASTEXITCODE
}
foreach ($i in 1..3) {
    $t = Measure-Command {
        & nrfjprog -f NRF52 --snr $sn --program $hex --sectorerase --verify *> "C:\ncs\tmp\bt\nflash$i.log"
        & nrfjprog -f NRF52 --snr $sn --pinreset *>> "C:\ncs\tmp\bt\nflash$i.log"
    }
    "nrfjprog$i,{0:N1},{1}" -f $t.TotalSeconds, $LASTEXITCODE
}
Select-String -Path 'C:\ncs\tmp\bt\wflash1.log' -Pattern 'runner|Flashing|nrfutil|jlink' | Select-Object -First 4 | ForEach-Object { $_.Line }
