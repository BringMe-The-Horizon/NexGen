param([string]$BuildTools = '',
      [ValidateSet('path_kernel','combat_kernel','terrain_kernel')][string[]]$Kernels = @('path_kernel','combat_kernel','terrain_kernel'))
$ErrorActionPreference = 'Stop'
if (-not $BuildTools) {
    $locator = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (-not (Test-Path -LiteralPath $locator)) { throw 'Installed Visual C++ Build Tools are required; nothing will be downloaded.' }
    $BuildTools = & $locator -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
}
$setup = Join-Path $BuildTools 'VC\Auxiliary\Build\vcvars64.bat'
if (-not (Test-Path -LiteralPath $setup)) { throw 'The installed x64 compiler environment is unavailable.' }
New-Item -ItemType Directory -Force -Path (Join-Path $PSScriptRoot '..\ai\combat') | Out-Null
foreach ($kernel in $Kernels) {
$source = Join-Path $PSScriptRoot ($kernel+'.cpp')
$output = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot ('..\ai\combat\'+$kernel+'.dll')))
$build = Join-Path $PSScriptRoot 'build'
New-Item -ItemType Directory -Path $build -Force | Out-Null
$batch = Join-Path $build 'compile.cmd'
$object = Join-Path $build ($kernel+'.obj')
$library = Join-Path $build ($kernel+'.lib')
$commands = @(
    '@echo off',
    ('call "' + $setup + '" >nul'),
    'if errorlevel 1 exit /b %errorlevel%',
    ('cl /nologo /O2 /EHsc /std:c++17 /MT /LD /fp:strict "' + $source + '" /Fo:"' + $object + '" /Fe:"' + $output + '" /link /IMPLIB:"' + $library + '"'),
    'exit /b %errorlevel%'
)
[IO.File]::WriteAllLines($batch,$commands,[Text.Encoding]::Default)
& $env:ComSpec /d /c $batch
if ($LASTEXITCODE -ne 0) { throw "Native distance kernel build failed: $LASTEXITCODE" }
Get-FileHash -LiteralPath $output -Algorithm SHA256
}
