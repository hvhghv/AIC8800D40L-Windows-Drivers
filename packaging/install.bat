@echo off
setlocal EnableExtensions DisableDelayedExpansion
set "ps=%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe"
if defined PROCESSOR_ARCHITEW6432 set "ps=%SystemRoot%\Sysnative\WindowsPowerShell\v1.0\powershell.exe"
set "PSModulePath=%SystemRoot%\System32\WindowsPowerShell\v1.0\Modules"
set "quiet="
set "mode="
set "dual="
set "prepare="
:next
if "%~1"=="" goto run
if /i "%~1"=="--quiet" (
  set "quiet=-Quiet"
  shift /1
  goto next
)
if /i "%~1"=="-DriversOnly" (
  set "prepare=-DriversOnly"
  shift /1
  goto next
)
if /i "%~1"=="-Dual" (
  set "dual=-Dual"
  shift /1
  goto next
)
if /i "%~1"=="-CheckOnly" (
  set "mode=-CheckOnly"
  shift /1
  goto next
)
echo Usage: install.bat [-Dual or -DriversOnly] [-CheckOnly] [--quiet]
exit /b 2
:run
"%ps%" -NoLogo -NoProfile -NonInteractive -File "%~dp0install.ps1" %mode% %dual% %prepare% %quiet%
set "rc=%ERRORLEVEL%"
if not "%rc%"=="0" if not "%rc%"=="3010" echo Operation failed ^(exit %rc%^).
if not defined quiet pause
exit /b %rc%
