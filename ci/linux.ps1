Get-Command docker -ErrorAction Stop | Out-Null
$image = 'hs-ci'
$export = if ($env:HS_EXPORT) { $env:HS_EXPORT } else { 'C:\ncs\tmp\lx' }
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..') -ErrorAction Stop).Path
$dockerfileHash = (Get-FileHash (Join-Path $repo 'ci\Dockerfile') -Algorithm SHA256).Hash.ToLowerInvariant()

$labels = & docker image inspect --format '{{json .Config.Labels}}' $image 2>$null
$imageHash = if ($LASTEXITCODE -eq 0 -and $labels) { ($labels | ConvertFrom-Json).'hs.dockerfile' } else { $null }
if ($imageHash -ne $dockerfileHash) {
    & docker build --quiet --label "hs.dockerfile=$dockerfileHash" -t $image (Join-Path $repo 'ci') | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "docker build failed with exit $LASTEXITCODE" }
}

New-Item -ItemType Directory -Force $export -ErrorAction Stop | Out-Null
& docker run --rm -i -v "${repo}:/src:ro" -v hs-ncs:/ncs -v hs-out:/out -v "${export}:/export" `
    -e HS_EXPORT=/export $image bash /src/ci/linux.sh @args
exit $LASTEXITCODE
