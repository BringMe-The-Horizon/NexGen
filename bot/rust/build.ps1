# Requires Rust x64 MSVC, the Visual C++ tools, and protoc on PATH (or PROTOC).
# -TestMod uses the MOD tests. -Test also needs the external NX_EVIDENCE replay data.
[CmdletBinding()]
param([switch]$Offline, [switch]$Test, [switch]$TestMod)
$ErrorActionPreference = 'Stop'
$previous = $env:RUSTFLAGS
Push-Location $PSScriptRoot
try {
    $env:RUSTFLAGS = "$previous -C target-feature=+crt-static".Trim()
    $options = @('--locked', '--release', '--target', 'x86_64-pc-windows-msvc')
    if ($Offline) { $options += '--offline' }
    & cargo build @options
    if ($LASTEXITCODE) { throw 'Rust build failed' }
    $target = if ($env:CARGO_TARGET_DIR) { $env:CARGO_TARGET_DIR } else { 'target' }
    Get-FileHash -LiteralPath "$target/x86_64-pc-windows-msvc/release/nexgen-rust.exe","$target/x86_64-pc-windows-msvc/release/launcher.exe"
    if ($Test -or $TestMod) {
        if (!(Test-Path -LiteralPath '../../data/rulesmd.ini')) { throw 'Tests require the matching data/rulesmd.ini from your own installation.' }
        if (!(Test-Path -LiteralPath '../../YURI/spawn.ini')) { throw 'Tests require a local YURI/spawn.ini, e.g. [Settings] on one line and Superweapons=yes on the next.' }
        if ($Test) {
            if (!$env:NX_EVIDENCE) { throw 'The full suite requires NX_EVIDENCE with the original replay data. Use -TestMod for standalone MOD tests.' }
            & cargo test @options -- --test-threads=4
        } else {
            & cargo test @options --bin nexgen-rust 'brain::mod_rules_tests::' -- --test-threads=4
        }
        if ($LASTEXITCODE) { throw 'Tests failed' }
    }
} finally {
    Pop-Location
    $env:RUSTFLAGS = $previous
}
