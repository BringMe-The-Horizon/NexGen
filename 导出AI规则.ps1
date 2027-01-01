# MOD 作者在自己的开发目录运行。只生成规则包和相应清单，不改动当前游戏。
param(
    [Parameter(Mandatory=$true)][string]$Rules,
    [Parameter(Mandatory=$true)][string]$OutputDirectory
)
$ErrorActionPreference='Stop'
$source=(Resolve-Path -LiteralPath $Rules).Path
$dest=$ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDirectory)
if (Test-Path -LiteralPath $dest) {throw '输出目录已经存在，请换一个新目录。'}
$manifest=Get-Content -Encoding UTF8 -Raw -LiteralPath (Join-Path $PSScriptRoot 'mp-files.json') | ConvertFrom-Json
$exe=Join-Path $PSScriptRoot 'bot\nexgen-rust.exe'
$target=Join-Path $dest 'data\NexGen.rules'
$null=New-Item -ItemType Directory -Path $dest
$null=New-Item -ItemType Directory -Path (Join-Path $dest 'data')
& $exe compile-rules $source $target
if ($LASTEXITCODE -ne 0) {throw '导出失败，请确认输入是已合并的完整 rules 文件。'}
$manifest.files.'data/rulesmd.ini'='-'
$manifest.files.'data/NexGen.rules'=(Get-FileHash -Algorithm SHA256 -LiteralPath $target).Hash.ToLowerInvariant()
$manifest.version=$manifest.version+'-pack'
$utf8=New-Object System.Text.UTF8Encoding($false)
[IO.File]::WriteAllText((Join-Path $dest 'mp-files.json'),($manifest | ConvertTo-Json -Depth 5),$utf8)
Write-Output "已生成 $target 和玩家版联机清单。"
Write-Output '把两者合入同版本发布副本。去掉副本中的 data\rulesmd.ini，确认 YURI 中没有多余的明文覆盖。保留 MOD 正常运行所需的游戏资源。'
Write-Output '此操作只更新两项规则摘要。作者改过的其他游戏文件和配置需另核对。'

