param(
    [string]$Port = 'COM12',
    [string]$Serial = '1050221418',
    [string]$Out = 'docs\assets\operations\data\o13\console.txt',
    [int]$Runs = 5
)
$p = New-Object System.IO.Ports.SerialPort $Port, 115200
$p.Open()
function Send-Cmd([string]$Cmd, [int]$WaitMs) {
    $p.Write("$Cmd`r`n")
    Start-Sleep -Milliseconds $WaitMs
    Add-Content $Out "### $Cmd`n$($p.ReadExisting())"
}
function Reset-Pin {
    & nrfjprog --pinreset -s $Serial *> $null
    Start-Sleep -Milliseconds 2500
    Add-Content $Out $p.ReadExisting()
}
Set-Content $Out ''
for ($i = 0; $i -lt $Runs; $i++) {
    Add-Content $Out "=== A pin reset, nothing waiting $i"
    Reset-Pin
}
for ($i = 0; $i -lt $Runs; $i++) {
    Send-Cmd 'hs crash clear' 1500
    Add-Content $Out "=== B crash waiting, nothing stored $i"
    Send-Cmd 'hs crash test panic' 4000
}
for ($i = 0; $i -lt $Runs; $i++) {
    Add-Content $Out "=== C crash waiting, report stored $i"
    Send-Cmd 'hs crash test panic' 4000
}
Send-Cmd 'hs crash clear' 1500
for ($i = 0; $i -lt $Runs; $i++) {
    Add-Content $Out "=== D WRITE_ERROR failure report $i"
    Send-Cmd 'hs store fault 1' 500
    Send-Cmd 'hs press short' 8000
    Send-Cmd 'hs store fault 0' 500
    Reset-Pin
}
Send-Cmd 'hs crash show' 1500
Send-Cmd 'hs crash clear' 1500
$p.Close()
