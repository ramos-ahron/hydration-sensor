param([string]$Src, [string]$Out, [string]$Conf = "")
if (-not $env:HS_NCS_ENV) { throw "Set HS_NCS_ENV to the script that loads the NCS v3.2.4 environment" }
. $env:HS_NCS_ENV
$westArgs = @("build", "-p", "always", "-b", "nrf52840dk/nrf52840", $Src, "-d", $Out)
if ($Conf) { $westArgs += @("--", "-DEXTRA_CONF_FILE=$Conf") }
& west @westArgs 2>&1 | Tee-Object -FilePath "$Out.log" | Select-String -Pattern "error|warning|FLASH:|RAM:|Memory region" | ForEach-Object { $_.Line }
exit $LASTEXITCODE
