@echo off
setlocal EnableExtensions DisableDelayedExpansion
set "ps=%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe"
if defined PROCESSOR_ARCHITEW6432 set "ps=%SystemRoot%\Sysnative\WindowsPowerShell\v1.0\powershell.exe"
set "PSModulePath=%SystemRoot%\System32\WindowsPowerShell\v1.0\Modules"
"%ps%" -NoLogo -NoProfile -NonInteractive -File "%~dp0diagnose.ps1"
set "rc=%ERRORLEVEL%"
if not "%rc%"=="0" (
  echo Unable to complete diagnostics. Showing the loader status instead.
  "%~dp0AIC8800Loader.exe" --status
  echo Log: "%ProgramFiles%\AIC8800Loader\AIC8800Loader.log"
)
if /i not "%~1"=="--quiet" pause
exit /b %rc%
