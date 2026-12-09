Get-Command docker -ErrorAction Stop | Out-Null
$image = 'hs-ci'
$export = if ($env:HS_EXPORT) { $env:HS_EXPORT } else { 'C:\ncs\tmp\lx' }
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..') -ErrorAction Stop).Path

& docker build --quiet -t $image (Join-Path $repo 'ci') | Out-Null
if ($LASTEXITCODE -ne 0) { throw "docker build failed with exit $LASTEXITCODE" }

New-Item -ItemType Directory -Force $export -ErrorAction Stop | Out-Null
& docker run --rm -i -v "${repo}:/src:ro" -v hs-ncs:/ncs -v hs-out:/out -v "${export}:/export" `
    -e HS_EXPORT=/export $image bash /src/ci/linux.sh @args
exit $LASTEXITCODE
