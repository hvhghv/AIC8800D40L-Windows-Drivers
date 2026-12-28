@echo off
setlocal
if not defined AIC_VCVARS exit /b 1
call "%AIC_VCVARS%" || exit /b 1
cd /d "%~dp0build" || exit /b 1
set "FLAGS=/nologo /std:c++17 /permissive- /EHsc /utf-8 /W4 /WX /O2 /MT /DNOMINMAX /DWIN32_LEAN_AND_MEAN /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0A00 /guard:cf"
rc.exe /nologo /fo firmware.res firmware.rc || exit /b 1
cl %FLAGS% ..\tests\board_tests.cpp /Fe:board_tests.exe || exit /b 1
board_tests.exe || exit /b 1
cl %FLAGS% ..\src\rom.cpp ..\tests\rom_tests.cpp /Fe:rom_tests.exe || exit /b 1
rom_tests.exe || exit /b 1
cl %FLAGS% ..\src\main.cpp ..\src\service.cpp ..\src\device.cpp ..\src\install.cpp ..\src\usb.cpp rom.obj firmware.res /Fe:AIC8800Loader.exe /link /DYNAMICBASE /NXCOMPAT /GUARD:CF /HIGHENTROPYVA /INCREMENTAL:NO advapi32.lib cfgmgr32.lib wlanapi.lib iphlpapi.lib bcrypt.lib shell32.lib ole32.lib uuid.lib || exit /b 1
AIC8800Loader.exe --check-image || exit /b 1
exit /b 0
