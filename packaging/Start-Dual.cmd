@echo off
setlocal EnableExtensions DisableDelayedExpansion
set "ps=%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe"
if defined PROCESSOR_ARCHITEW6432 set "ps=%SystemRoot%\Sysnative\WindowsPowerShell\v1.0\powershell.exe"
set "PSModulePath=%SystemRoot%\System32\WindowsPowerShell\v1.0\Modules"
set "quiet="
if /i "%~1"=="--quiet" set "quiet=-Quiet"
"%ps%" -NoLogo -NoProfile -File "%~dp0Start-Dual.ps1" %quiet%
set "rc=%errorlevel%"
if /i not "%~1"=="--quiet" pause
exit /b %rc%
