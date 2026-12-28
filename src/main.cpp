#include "app.hpp"
#include "usb.hpp"
#include "board.hpp"
#include <cwchar>
#include <shlobj.h>
#include <shellapi.h>
#include <iostream>
#include <string>

namespace {
int elevated(const std::wstring& option) {
    wchar_t exe[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(nullptr,exe,MAX_PATH);
    if (!len || len==MAX_PATH) aic::failWin("Program path too long");
    SHELLEXECUTEINFOW si{};
    si.cbSize=sizeof(si);
    si.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_NOASYNC;
    si.lpVerb=L"runas";
    si.lpFile=exe;
    si.lpParameters=option.c_str();
    si.nShow=SW_SHOWNORMAL;
    if (!ShellExecuteExW(&si)) aic::failWin("Administrator permission required");
    aic::Handle proc(si.hProcess,CloseHandle);
    if (WaitForSingleObject(proc.get(),INFINITE)!=WAIT_OBJECT_0) aic::failWin("Installer wait failed");
    DWORD result=1;
    if (!GetExitCodeProcess(proc.get(),&result)) aic::failWin("Cannot retrieve installer result");
    if (result) std::cerr<<"操作失败，请以管理员身份运行以查看详细信息。\n";
    else std::cout<<"操作已完成。\n";
    return static_cast<int>(result);
}
}

int wmain(int argc,wchar_t** argv) {
    using namespace aic;
    try {
        if (!SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32)) failWin("DLL path setup");
        std::wstring op=argc==1 ? L"--status" : argv[1];
        if (argc!=2 && argc!=1) op=L"--help";
        if (op==L"--service") return dispatchService();
        SetConsoleOutputCP(CP_UTF8);
        constexpr wchar_t manual[] = L"--load-dual=";
        const bool oneShot=op.rfind(manual,0)==0;
        ULONGLONG mac=0;
        if (oneShot) {
            const auto value=op.substr(_countof(manual)-1);
            if (value.size()!=12 || value.find_first_not_of(L"0123456789ABCDEFabcdef")!=std::wstring::npos ||
                !validMac(mac=std::wcstoull(value.c_str(),nullptr,16)))
                throw std::runtime_error("Invalid commercial adapter address");
        }
        if (op==L"--install" || op==L"--install-dual" || op==L"--uninstall" || op==L"--load" || oneShot) {
            if (!IsUserAnAdmin()) return elevated(op);
            if (op==L"--load" || oneShot) {
                Handle cancel(CreateEventW(nullptr,TRUE,FALSE,nullptr),CloseHandle);
                if (!cancel) failWin("Cannot create event");
                return runOnce(cancel.get(),false,mac);
            }
            setup(op==L"--uninstall", op==L"--install-dual" ? commercialPeer() : 0);
        } else if (op==L"--check-peer") {
            (void)commercialPeer();
            std::cout<<"One eligible WLAN with a permanent address. No changes made.\n";
        } else if (op==L"--check-image") {
            (void)firmware();
            std::cout<<"gtxaspec U02 IPC firmware bundle SHA-256 OK (5 files, 384668 bytes).\n";
        } else if (op==L"--status" || op==L"--check") {
            if (op==L"--status") {
                printService();
                std::cout << (registeredPeer() ? "Mode: dual (commercial adapter registered)\n"
                                               : "Mode: single (no commercial adapter registered)\n");
                std::cout<<deviceStatus()<<'\n';
            }
            prerequisites();
            std::cout<<"gtxaspec U02 IPC 固件 SHA-256 及 UsbDk 接口检查通过。\n";
        } else {
            std::cout<<"AIC8800Loader.exe --install | --install-dual | --check-peer | --uninstall | --status | --check | --check-image | --load\n";
            return op==L"--help" ? 0 : 1;
        }
        return 0;
    } catch (const std::exception& e) {
        std::cerr<<"ERROR: "<<e.what()<<'\n';
        return 1;
    }
}

