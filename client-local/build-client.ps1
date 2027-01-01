# PowerShell 7, .NET SDK 10, .NET Framework 4.8, WindowsDX.
# The official client tree e929fc79af34338b6636e151c7e23187377a6337
# supplies References/Facepunch.Steamworks.2.4.1.nupkg.
[CmdletBinding()]
param([string]$Dotnet='dotnet', [string]$OutDir=(Join-Path $PSScriptRoot 'build'), [switch]$Offline)
$ErrorActionPreference='Stop'
$client=(Resolve-Path (Join-Path $PSScriptRoot '../client')).Path
$OutDir=[IO.Path]::GetFullPath($OutDir)
$package=Join-Path $client 'References/Facepunch.Steamworks.2.4.1.nupkg'
if (!(Test-Path -LiteralPath $package) -or (Get-FileHash -LiteralPath $package).Hash -ne '9C5024F8E45A7094487CCD1E8501D21237C296BCE507E66126B97D8781B5A38B') {
    throw 'Copy the pinned CnCNet client package into client/References/ before building. See README.md.'
}
$publish=Join-Path $OutDir 'Resources/Binaries/Windows'
if (Test-Path -LiteralPath $OutDir) {throw 'Use a new output folder with -OutDir.'}
New-Item -ItemType Directory -Path $publish -Force | Out-Null
Push-Location $client
try {
    $argsList=@('publish','DXMainClient/DXMainClient.csproj','-c','WindowsDXRelease','-f','net48','-o',$publish,
                '-p:DisableGitVersionTask=true','-p:SatelliteResourceLanguages=en','-v:minimal')
    if ($Offline) { $argsList+=@('-p:NuGetAudit=false',"-p:RestoreSources=$client/References") }
    & $Dotnet @argsList
    if ($LASTEXITCODE) { throw 'Client build failed.' }
    $compiler=Join-Path $env:WINDIR 'Microsoft.NET/Framework64/v4.0.30319/csc.exe'
    & $compiler /nologo /target:winexe /reference:System.Windows.Forms.dll "/out:$OutDir\RA2AI.exe" "$PSScriptRoot\ClientLauncher.cs"
    if ($LASTEXITCODE) { throw 'Launcher build failed.' }
    Get-FileHash -LiteralPath "$OutDir/RA2AI.exe","$OutDir/Resources/clientdx.exe"
} finally { Pop-Location }
