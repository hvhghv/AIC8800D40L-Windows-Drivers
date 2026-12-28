#pragma once
#include <windows.h>
#include <memory>
#include <stdexcept>
#include <string>
#include "rom.hpp"

namespace aic {
inline constexpr wchar_t serviceName[] = L"AIC8800Loader";
inline constexpr wchar_t hardwareId[] = L"USB\\VID_A69C&PID_8D80";
inline constexpr wchar_t stateKey[] =
    L"SYSTEM\\CurrentControlSet\\Services\\AIC8800Loader\\Parameters";
inline constexpr GUID usbClass = {0xa5dcbf10,0x6530,0x11d2,{0x90,0x1f,0x00,0xc0,0x4f,0xb9,0x51,0xed}};
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;

[[noreturn]] inline void failWin(const char* what, DWORD code = GetLastError()) {
    throw std::runtime_error(std::string(what)+" (Win32 "+std::to_string(code)+")");
}
std::string utf8(const std::wstring& text);
Bytes firmware();
void prerequisites();
ULONGLONG registeredPeer();
ULONGLONG commercialPeer();
int runOnce(HANDLE cancel, bool automatic, ULONGLONG manualPeer = 0);
std::string deviceStatus();
void report(const std::string& message);
int dispatchService();
void setup(bool remove, ULONGLONG peer = 0);
void printService();
} // namespace aic

