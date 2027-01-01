param([string]$PythonRoot = '')
$ErrorActionPreference='Stop'
if (-not $PythonRoot) { $PythonRoot=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\tools\python312')) }
$include=Join-Path $PythonRoot 'include'
$library=Join-Path $PythonRoot 'libs\python312.lib'
if (-not (Test-Path -LiteralPath (Join-Path $include 'Python.h')) -or -not (Test-Path -LiteralPath $library)) {
    throw 'Installed Python 3.12 SDK is required; nothing will be downloaded.'
}
$locator=Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path -LiteralPath $locator)) { throw 'Installed Visual C++ Build Tools are required.' }
$installed=& $locator -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$setup=Join-Path $installed 'VC\Auxiliary\Build\vcvars64.bat'
if (-not (Test-Path -LiteralPath $setup)) { throw 'Installed x64 compiler is unavailable.' }
$build=Join-Path $PSScriptRoot 'build_heuristic'
[void](New-Item -ItemType Directory -Path $build -Force)
$source=Join-Path $PSScriptRoot 'heuristic_kernel.cpp'
$output=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\ai\combat\heuristic_kernel.dll'))
New-Item -ItemType Directory -Force -Path (Split-Path -Parent $output) | Out-Null
$object=Join-Path $build 'heuristic_kernel.obj'
$implib=Join-Path $build 'heuristic_kernel.lib'
$batch=Join-Path $build 'compile.cmd'
$lines=@('@echo off',('call "'+$setup+'" >nul'),'if errorlevel 1 exit /b %errorlevel%',
    ('cl /nologo /O2 /EHsc /std:c++17 /MD /LD /fp:strict /I"'+$include+'" "'+$source+'" "'+$library+'" /Fo:"'+$object+'" /Fe:"'+$output+'" /link /IMPLIB:"'+$implib+'"'),
    'exit /b %errorlevel%')
[IO.File]::WriteAllLines($batch,$lines,[Text.Encoding]::Default)
& $env:ComSpec /d /c $batch
if ($LASTEXITCODE -ne 0) { throw 'Exact heuristic companion build failed.' }
Get-FileHash -LiteralPath $output -Algorithm SHA256
