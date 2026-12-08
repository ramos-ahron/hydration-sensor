[CmdletBinding()]
param(
    [Parameter(Mandatory = $true, Position = 0)]
    [ValidateSet('setup', 'twister', 'sanitize', 'coverage', 'fuzz', 'tidy')]
    [string]$Task,
    [Parameter(ValueFromRemainingArguments = $true)]
    [string[]]$TaskArgs = @(),
    [string]$Image = 'hs-ci',
    [string]$Export = $(if ($env:HS_EXPORT) { $env:HS_EXPORT } else { 'C:\ncs\tmp\lx' })
)

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path

& docker build --quiet -t $Image (Join-Path $repo 'ci') | Out-Null
if ($LASTEXITCODE -ne 0) { throw "docker build failed with exit $LASTEXITCODE" }

New-Item -ItemType Directory -Force $Export | Out-Null
& docker run --rm -i -v "${repo}:/src:ro" -v hs-ncs:/ncs -v hs-out:/out -v "${Export}:/export" `
    -e HS_EXPORT=/export $Image bash /src/ci/linux.sh $Task @TaskArgs
exit $LASTEXITCODE
