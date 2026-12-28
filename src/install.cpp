#include "app.hpp"
#include <winsvc.h>
#include <shlobj.h>
#include <iostream>
#include <vector>
#include <cwchar>

namespace aic {
namespace {
using Sc = std::unique_ptr<std::remove_pointer_t<SC_HANDLE>, decltype(&CloseServiceHandle)>;
constexpr wchar_t display[] = L"AIC8800D80 Wi-Fi RAM Loader (C7)";
constexpr wchar_t binary[] = L"\\AIC8800Loader.exe";
std::wstring folder() {
    PWSTR path=nullptr;
    const HRESULT hr=SHGetKnownFolderPath(FOLDERID_ProgramFilesX64,0,nullptr,&path);
    if (FAILED(hr) || !path) throw std::runtime_error("Program Files unavailable");
    const std::wstring dir=std::wstring(path)+L"\\AIC8800Loader";
    CoTaskMemFree(path);
    return dir;
}
std::wstring command(const std::wstring& dir) {
    return L"\""+dir+binary+L"\" --service";
}

Sc manager(DWORD rights) {
    Sc scm(OpenSCManagerW(nullptr,nullptr,rights),CloseServiceHandle);
    if (!scm) failWin("OpenSCManager");
    return scm;
}
Sc find(SC_HANDLE scm,DWORD rights) {
    Sc svc(OpenServiceW(scm,serviceName,rights),CloseServiceHandle);
    if (!svc && GetLastError()!=ERROR_SERVICE_DOES_NOT_EXIST) failWin("OpenService");
    return svc;
}
DWORD stateOf(SC_HANDLE svc) {
    SERVICE_STATUS st{};
    if (!QueryServiceStatus(svc,&st)) failWin("QueryServiceStatus");
    return st.dwCurrentState;
}
void stop(SC_HANDLE svc) {
    SERVICE_STATUS st{};
    if (stateOf(svc)==SERVICE_STOPPED) return;
    if (!ControlService(svc,SERVICE_CONTROL_STOP,&st)) {
        const DWORD err=GetLastError();
        if (err!=ERROR_SERVICE_NOT_ACTIVE && err!=ERROR_SERVICE_CANNOT_ACCEPT_CTRL)
            failWin("ControlService",err);
    }
    for (int i=0;i<200;++i) {
        if (stateOf(svc)==SERVICE_STOPPED) return;
        Sleep(100);
    }
    throw std::runtime_error("Service still busy. Retry after upload finishes.");
}

void validate(SC_HANDLE svc,const std::wstring& dir) {
    DWORD size=0;
    QueryServiceConfigW(svc,nullptr,0,&size);
    if (!size) failWin("Cannot size service configuration");
    std::vector<BYTE> data(size);
    auto conf=reinterpret_cast<QUERY_SERVICE_CONFIGW*>(data.data());
    if (!QueryServiceConfigW(svc,conf,size,&size)) failWin("QueryServiceConfig");
    if (conf->dwServiceType!=SERVICE_WIN32_OWN_PROCESS ||
        _wcsicmp(conf->lpBinaryPathName,command(dir).c_str()) ||
        _wcsicmp(conf->lpDisplayName,display) || _wcsicmp(conf->lpServiceStartName,L"LocalSystem"))
        throw std::runtime_error("An unrelated service already uses this name. No change made.");
}

void setTrigger(SC_HANDLE svc) {
    // SCM compares a device hardware ID, not the instance serial number.
    GUID type=usbClass;
    wchar_t id[]=L"USB\\VID_A69C&PID_8D80";
    SERVICE_TRIGGER_SPECIFIC_DATA_ITEM data{SERVICE_TRIGGER_DATA_TYPE_STRING,
                                           sizeof(id),reinterpret_cast<PBYTE>(id)};
    SERVICE_TRIGGER trig{SERVICE_TRIGGER_TYPE_DEVICE_INTERFACE_ARRIVAL,
                         SERVICE_TRIGGER_ACTION_SERVICE_START,&type,1,&data};
    SERVICE_TRIGGER_INFO info{1,&trig,nullptr};
    if (!ChangeServiceConfig2W(svc,SERVICE_CONFIG_TRIGGER_INFO,&info))
        failWin("Unable to configure USB arrival trigger");
}

bool hasTrigger(SC_HANDLE svc) {
    DWORD needed=0;
    QueryServiceConfig2W(svc,SERVICE_CONFIG_TRIGGER_INFO,nullptr,0,&needed);
    if (!needed) return false;
    std::vector<BYTE> buf(needed);
    if (!QueryServiceConfig2W(svc,SERVICE_CONFIG_TRIGGER_INFO,buf.data(),needed,&needed))
        failWin("QueryServiceConfig2");
    const auto& info=*reinterpret_cast<const SERVICE_TRIGGER_INFO*>(buf.data());
    if (info.cTriggers!=1 || !info.pTriggers) return false;
    const auto& t=info.pTriggers[0];
    return t.dwTriggerType==SERVICE_TRIGGER_TYPE_DEVICE_INTERFACE_ARRIVAL &&
           t.dwAction==SERVICE_TRIGGER_ACTION_SERVICE_START &&
           t.pTriggerSubtype && IsEqualGUID(*t.pTriggerSubtype,usbClass) &&
           t.cDataItems==1 && t.pDataItems &&
           t.pDataItems->dwDataType==SERVICE_TRIGGER_DATA_TYPE_STRING &&
           t.pDataItems->cbData==sizeof(hardwareId) && t.pDataItems->pData &&
           memcmp(t.pDataItems->pData,hardwareId,sizeof(hardwareId))==0;
}

void deleteFile(const std::wstring& path) {
    for (int retry=0;retry<30;++retry) {
        if (DeleteFileW(path.c_str())) return;
        const auto code=GetLastError();
        if (code==ERROR_FILE_NOT_FOUND || code==ERROR_PATH_NOT_FOUND) return;
        if (code!=ERROR_ACCESS_DENIED && code!=ERROR_SHARING_VIOLATION) failWin("DeleteFile",code);
        Sleep(100);
    }
    throw std::runtime_error("Cannot remove installed file. Please close AIC8800Loader.exe.");
}
void protectPath(const std::wstring& name) {
    const auto attr=GetFileAttributesW(name.c_str());
    if (attr!=INVALID_FILE_ATTRIBUTES && (attr&FILE_ATTRIBUTE_REPARSE_POINT))
        throw std::runtime_error("Unexpected reparse point in install location");
}
} // namespace

void printService() {
    auto scm=manager(SC_MANAGER_CONNECT);
    auto svc=find(scm.get(),SERVICE_QUERY_CONFIG|SERVICE_QUERY_STATUS);
    if (!svc) { std::cout<<"Service not installed.\n"; return; }
    std::cout<<"Service: "<<(stateOf(svc.get())==SERVICE_STOPPED?"stopped":"active")
             <<" | USB trigger: "<<(hasTrigger(svc.get())?"A69C:8D80":"missing or unexpected")<<"\n";
}

void setup(bool remove, ULONGLONG peer) {
    const std::wstring dir=folder(), exe=dir+binary, log=dir+L"\\AIC8800Loader.log";
    auto scm=manager(SC_MANAGER_CONNECT|(remove ? 0 : SC_MANAGER_CREATE_SERVICE));
    auto svc=find(scm.get(),SERVICE_QUERY_CONFIG|SERVICE_QUERY_STATUS|SERVICE_CHANGE_CONFIG|
                            SERVICE_STOP|SERVICE_START|DELETE);
    wchar_t self[MAX_PATH]{};
    DWORD n=GetModuleFileNameW(nullptr,self,MAX_PATH);
    if (!n || n==MAX_PATH) failWin("Executable path unavailable");
    if (!_wcsicmp(self,exe.c_str()))
        throw std::runtime_error("Run setup from the portable package, not the installed copy.");
    protectPath(dir);
    protectPath(exe);
    protectPath(log);
    if (svc) validate(svc.get(),dir);
    if (remove) {
        if (!svc) { std::cout<<"服务未安装，无需卸载。\n"; return; }
        stop(svc.get());
        if (!DeleteService(svc.get())) failWin("DeleteService");
        svc.reset();
        deleteFile(exe);
        deleteFile(log);
        if (!RemoveDirectoryW(dir.c_str()) && GetLastError()!=ERROR_PATH_NOT_FOUND)
            std::cout<<"安装目录中还有其他文件，已保留目录。\n";
        std::cout<<"已移除 AIC8800Loader 服务。UsbDk 和原厂驱动均已保留。\n";
        return;
    }
    prerequisites();
    Sc usbdk(OpenServiceW(scm.get(),L"UsbDk",SERVICE_QUERY_STATUS),CloseServiceHandle);
    if (!usbdk) throw std::runtime_error("UsbDk driver is not installed");
    const bool fresh=!svc;
    const auto previousPeer = fresh ? 0 : registeredPeer();
    bool peerChanged = false;
    if (fresh) {
        if (!CreateDirectoryW(dir.c_str(),nullptr)) failWin("Cannot create new protected installation directory");
    } else stop(svc.get());
    const auto prev=exe+L".previous", next=exe+L".installing";
    bool staged=false, placed=false;
    try {
        if (!CopyFileW(self,next.c_str(),TRUE)) failWin("Cannot stage executable");
        staged=true;
        if (fresh) {
            if (!MoveFileExW(next.c_str(),exe.c_str(),MOVEFILE_WRITE_THROUGH))
                failWin("Cannot place executable");
        } else {
            if (GetFileAttributesW(prev.c_str())!=INVALID_FILE_ATTRIBUTES)
                throw std::runtime_error("Unexpected leftover backup in install directory");
            if (!ReplaceFileW(exe.c_str(),next.c_str(),prev.c_str(),0,nullptr,nullptr))
                failWin("Cannot replace installed executable");
        }
        staged=false;
        placed=true;
        if (fresh) {
            svc.reset(CreateServiceW(scm.get(),serviceName,display,SERVICE_CHANGE_CONFIG|
                        SERVICE_QUERY_CONFIG|SERVICE_QUERY_STATUS|SERVICE_START|DELETE,
                        SERVICE_WIN32_OWN_PROCESS,SERVICE_DEMAND_START,SERVICE_ERROR_NORMAL,
                        command(dir).c_str(),nullptr,nullptr,nullptr,nullptr,nullptr));
            if (!svc) failWin("CreateService");
        } else if (!ChangeServiceConfigW(svc.get(),SERVICE_NO_CHANGE,SERVICE_DEMAND_START,
                    SERVICE_NO_CHANGE,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr))
            failWin("Cannot configure demand start");
        wchar_t desc[]=L"Loads verified Wi-Fi firmware into RAM for the C7 board on any high-speed USB port and exits.";
        SERVICE_DESCRIPTIONW description{desc};
        if (!ChangeServiceConfig2W(svc.get(),SERVICE_CONFIG_DESCRIPTION,&description))
            failWin("Cannot set service description");
        // Persist only the physical address, never a particular USB port.
        // An ordinary update must not silently remove an existing dual-card guard.
        if (peer) {
            if (commercialPeer() != peer) throw std::runtime_error("Commercial adapter changed during setup");
            const auto rc = RegSetKeyValueW(HKEY_LOCAL_MACHINE,stateKey,L"CommercialMac",
                                             REG_QWORD,&peer,sizeof(peer));
            if (rc != ERROR_SUCCESS) failWin("Cannot register commercial adapter",rc);
            peerChanged = true;
        }
        setTrigger(svc.get());
        if (!hasTrigger(svc.get())) throw std::runtime_error("USB trigger readback failed");
        if (!StartServiceW(svc.get(),0,nullptr) && GetLastError()!=ERROR_SERVICE_ALREADY_RUNNING)
            failWin("Initial service start failed");
    } catch (...) {
        if (peerChanged && !fresh) {
            if (previousPeer) RegSetKeyValueW(HKEY_LOCAL_MACHINE,stateKey,L"CommercialMac",
                                              REG_QWORD,&previousPeer,sizeof(previousPeer));
            else RegDeleteKeyValueW(HKEY_LOCAL_MACHINE,stateKey,L"CommercialMac");
        }
        if (staged) DeleteFileW(next.c_str());
        if (fresh) {
            if (svc) DeleteService(svc.get());
            if (placed) DeleteFileW(exe.c_str());
            RemoveDirectoryW(dir.c_str());
        } else if (placed) {
            if (!MoveFileExW(prev.c_str(),exe.c_str(),MOVEFILE_REPLACE_EXISTING))
                std::cerr<<"Previous executable retained as .previous in installation directory.\n";
        }
        throw;
    }
    if (!fresh) deleteFile(prev);
    std::cout<<"已配置 AIC8800Loader，触发条件为 USB\\VID_A69C&PID_8D80。\n"
             <<"日志文件 "<<utf8(log)<<"\n";
}
} // namespace aic

