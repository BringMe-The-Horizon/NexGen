# Run from a mod development copy. Write a rules package and a manifest to a new directory.
param(
    [Parameter(Mandatory=$true)][string]$Rules,
    [Parameter(Mandatory=$true)][string]$OutputDirectory
)
$ErrorActionPreference='Stop'
$source=(Resolve-Path -LiteralPath $Rules).Path
$dest=$ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDirectory)
if (Test-Path -LiteralPath $dest) {throw 'The output directory already exists. Choose a new directory.'}
$manifest=Get-Content -Encoding UTF8 -Raw -LiteralPath (Join-Path $PSScriptRoot 'mp-files.json') | ConvertFrom-Json
$exe=Join-Path $PSScriptRoot 'bot\nexgen-rust.exe'
$target=Join-Path $dest 'data\NexGen.rules'
$null=New-Item -ItemType Directory -Path $dest
$null=New-Item -ItemType Directory -Path (Join-Path $dest 'data')
& $exe compile-rules $source $target
if ($LASTEXITCODE -ne 0) {throw 'Export failed. Check that the input is a complete, merged rules file.'}
$manifest.files.'data/rulesmd.ini'='-'
$manifest.files.'data/NexGen.rules'=(Get-FileHash -Algorithm SHA256 -LiteralPath $target).Hash.ToLowerInvariant()
$manifest.version=$manifest.version+'-pack'
$utf8=New-Object System.Text.UTF8Encoding($false)
[IO.File]::WriteAllText((Join-Path $dest 'mp-files.json'),($manifest | ConvertTo-Json -Depth 5),$utf8)
Write-Output "Created $target and the multiplayer manifest."
Write-Output 'Merge both into a matching release copy. Remove data\rulesmd.ini from that copy and check YURI for unintended text overrides. Keep all game assets required by the mod.'
Write-Output 'Only the two rules entries were updated. Check all other modified files and settings separately.'
