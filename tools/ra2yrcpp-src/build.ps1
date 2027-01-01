# Use the upstream ra2yrcpp 3rdparty directory at commit
# ee215f5a01f709c52b1fe4dd333d16cbe5d5f146 with its submodules initialized.
[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$Dependencies,
    [string]$MinGW='C:\msys64\mingw32',
    [string]$OutDir=(Join-Path $PSScriptRoot 'cbuild'),
    [ValidateRange(1,64)][int]$Jobs=4
)
$ErrorActionPreference='Stop'
$root=(Resolve-Path -LiteralPath $Dependencies).Path.Replace('\','/')
$MinGW=(Resolve-Path -LiteralPath $MinGW).Path.Replace('\','/')
$OutDir=[IO.Path]::GetFullPath($OutDir)
foreach ($dep in @('YRpp','xbyak','argparse','fmt','asio','websocketpp','protobuf/src')) {
    if (!(Test-Path -LiteralPath "$root/$dep")) { throw "Missing upstream dependency: $dep" }
}
$oldPath=$env:PATH
try {
    $env:PATH="$MinGW/bin;$oldPath"
    if ((& "$MinGW/bin/c++.exe" -dumpmachine) -notmatch '^i.86-') { throw '32-bit MinGW is required' }
    $opts=@('-S',$PSScriptRoot,'-B',$OutDir,'-G','MinGW Makefiles',
        "-DNEXGEN_DEPS=$root", '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_CXX_STANDARD=17', '-DRA2YRCPP_SYSTEM_PROTOBUF=ON',
        '-DRA2YRCPP_BUILD_CLI_TOOL=OFF','-DRA2YRCPP_BUILD_TESTS=OFF','-DRA2YRCPP_BUILD_MAIN_DLL=ON',
        "-DPROTOC_PATH=$MinGW/bin/protoc.exe", "-DPROTO_LIB=$MinGW/lib/libprotobuf.a",
        "-DCMAKE_C_COMPILER=$MinGW/bin/cc.exe", "-DCMAKE_CXX_COMPILER=$MinGW/bin/c++.exe",
        '-DCMAKE_CXX_FLAGS=-O2 -Wno-stringop-overread -Wno-array-bounds -Wno-return-type -Wno-inconsistent-missing-override')
    & "$MinGW/bin/cmake.exe" @opts
    if ($LASTEXITCODE) { throw 'CMake configuration failed' }
    & "$MinGW/bin/cmake.exe" --build $OutDir --target nexgen_dll ra2yrcpp_dll --parallel $Jobs
    if ($LASTEXITCODE) { throw 'Native build failed' }
    Get-FileHash -LiteralPath "$OutDir/bin/NexGen.dll","$OutDir/bin/libra2yrcpp.dll"
} finally { $env:PATH=$oldPath }
