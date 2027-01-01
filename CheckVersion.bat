@echo off
setlocal
chcp 65001 >nul
pushd "%~dp0"
"%~dp0bot\nexgen-rust.exe" check
set "rc=%errorlevel%"
popd
if /I not "%~1"=="--quiet" pause
exit /b %rc%
