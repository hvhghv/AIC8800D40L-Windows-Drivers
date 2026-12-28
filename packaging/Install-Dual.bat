@echo off
setlocal EnableExtensions DisableDelayedExpansion
if /i "%~1"=="-CheckOnly" (
  call "%~dp0install.bat" -Dual -CheckOnly --quiet
  exit /b
)
echo Connect ONLY the working commercial adapter. Unplug the DIY board.
echo This registers the commercial adapter permanent MAC for automatic dual-card loading.
choice /C YN /N /M "Register the working commercial card now? [Y/N] "
if not "%errorlevel%"=="1" exit /b 2
call "%~dp0install.bat" -Dual
exit /b %errorlevel%
