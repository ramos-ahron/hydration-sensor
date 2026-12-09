function Find-Nrfutil([string]$Toolchain) {
    if ($Toolchain) {
        $exe = Join-Path $Toolchain 'nrfutil\bin\nrfutil.exe'
        if (Test-Path $exe) { return $exe }
    }
    $root = if ($env:HS_NCS_ROOT) { $env:HS_NCS_ROOT } else { 'C:\ncs' }
    $found = Get-ChildItem (Join-Path $root 'toolchains\*\nrfutil\bin\nrfutil.exe') -ErrorAction SilentlyContinue |
        Sort-Object FullName | Select-Object -First 1
    if (-not $found) { return $null }
    return $found.FullName
}

function Invoke-Nrfutil([string]$Exe, [string[]]$ArgList) {
    $oldHome = $env:NRFUTIL_HOME
    try {
        $env:NRFUTIL_HOME = Join-Path (Split-Path (Split-Path $Exe)) 'home'
        & $Exe @ArgList
    } finally {
        $env:NRFUTIL_HOME = $oldHome
    }
}

function Select-DkSerials([string[]]$Lines) {
    $info = $Lines | Where-Object { $_ -match '^\{"type":"info"' } | ForEach-Object { $_ | ConvertFrom-Json }
    return @($info.data.devices | Where-Object { $_.traits.jlink -and $_.devkit.boardVersion -eq 'PCA10056' } |
        ForEach-Object { $_.serialNumber.TrimStart('0') })
}

function Get-DkSerials([string]$Nrfutil) {
    if ($Nrfutil) {
        $lines = @(Invoke-Nrfutil $Nrfutil @('device', 'list', '--json') 2>&1 | ForEach-Object { "$_" })
        if ($LASTEXITCODE -ne 0) {
            throw ("nrfutil device list failed (exit {0}): {1}" -f $LASTEXITCODE, (($lines | Select-Object -Last 3) -join ' '))
        }
        return @(Select-DkSerials $lines)
    }
    return @(& nrfjprog --ids 2>$null | Where-Object { $_ -match '^\d+$' })
}
