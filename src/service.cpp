#include "app.hpp"
#include "usb.hpp"
#include <winsvc.h>
#include <iostream>
#include <atomic>
#include <mutex>
#include <cwchar>
#include <string>
#include <vector>
#include <cstdio>

namespace aic {
std::string utf8(const std::wstring& text) {
    if (text.empty()) return {};
    const auto n = static_cast<int>(text.size());
    const int bytes=WideCharToMultiByte(CP_UTF8,0,text.data(),n,nullptr,0,nullptr,nullptr);
    if (!bytes) failWin("UTF-8 conversion failed");
    std::string out(bytes,0);
    WideCharToMultiByte(CP_UTF8,0,text.data(),n,out.data(),bytes,nullptr,nullptr);
    return out;
}

namespace {
SERVICE_STATUS_HANDLE scm{};
std::mutex controlLock;
bool stopping=false;
bool pending=false;
HANDLE cancelEvent=nullptr;
std::string origin;
constexpr wchar_t logName[]=L"AIC8800Loader.log";

std::wstring logPath() {
    wchar_t file[MAX_PATH]{};
    const auto len=GetModuleFileNameW(nullptr,file,MAX_PATH);
    if (!len || len==MAX_PATH) return {};
    const std::wstring exe(file);
    return exe.substr(0,exe.find_last_of(L'\\')+1)+logName;
}

void state(DWORD current, DWORD exitCode=0) {
    SERVICE_STATUS s{};
    s.dwServiceType=SERVICE_WIN32_OWN_PROCESS;
    s.dwCurrentState=current;
    if (current==SERVICE_RUNNING) s.dwControlsAccepted=SERVICE_ACCEPT_STOP|SERVICE_ACCEPT_TRIGGEREVENT;
    if (current==SERVICE_STOP_PENDING || current==SERVICE_START_PENDING) {
        s.dwWaitHint=15000;
        s.dwCheckPoint=1;
    }
    if (exitCode) {
        s.dwWin32ExitCode=ERROR_SERVICE_SPECIFIC_ERROR;
        s.dwServiceSpecificExitCode=exitCode;
    }
    SetServiceStatus(scm,&s);
}

DWORD WINAPI handler(DWORD code,DWORD,LPVOID,LPVOID) {
    if (code==SERVICE_CONTROL_INTERROGATE) return NO_ERROR;
    std::lock_guard<std::mutex> guard(controlLock);
    if (code==SERVICE_CONTROL_STOP) {
        if (!stopping) {
            stopping=true;
            state(SERVICE_STOP_PENDING);
            SetEvent(cancelEvent);
        }
        return NO_ERROR;
    }
    if (code==SERVICE_CONTROL_TRIGGEREVENT) {
        if (stopping) return ERROR_SHUTDOWN_IN_PROGRESS;
        pending=true;
        return NO_ERROR;
    }
    return ERROR_CALL_NOT_IMPLEMENTED;
}

void WINAPI serviceMain(DWORD argc,LPWSTR* argv) {
    scm=RegisterServiceCtrlHandlerExW(serviceName,handler,nullptr);
    if (!scm) return;
    state(SERVICE_START_PENDING);
    Handle cancel(CreateEventW(nullptr,TRUE,FALSE,nullptr),CloseHandle);
    if (!cancel) {state(SERVICE_STOPPED,1); return;}
    cancelEvent=cancel.get();
    origin=(argc>1 && !wcscmp(argv[1],SERVICE_TRIGGER_STARTED_ARGUMENT)) ? "USB trigger" : "SCM start";
    state(SERVICE_RUNNING);
    report("Started");
    DWORD failure=0;
    // Allow one pending arrival even if unplugging interrupted a transfer.
    // runOnce suppresses retries caused by redirection at the same location.
    for (unsigned pass=0;;++pass) {
        try {
            const int result = runOnce(cancelEvent,true);
            if (result==0) failure=0;
            else if (result==3) failure=3;
        } catch (const std::exception& e) {
            failure=1;
            report(std::string("Error: ")+e.what());
        }
        std::lock_guard<std::mutex> guard(controlLock);
        if (stopping || !pending || pass>=1) {
            if (!stopping) state(SERVICE_STOP_PENDING);
            stopping=true;
            break;
        }
        pending=false;
    }
    if (WaitForSingleObject(cancelEvent,0)==WAIT_OBJECT_0) failure=0;
    report(failure ? "Stopped with error" : "Stopped");
    state(SERVICE_STOPPED,failure);
}
} // namespace

void report(const std::string& msg) {
    if (!scm) { std::cout << msg << '\n'; return; }
    const auto path=logPath();
    if (path.empty()) return;
    Handle file(CreateFileW(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,
                            OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr),CloseHandle);
    if (file.get()==INVALID_HANDLE_VALUE) { file.release(); return; }
    LARGE_INTEGER length{};
    if (!GetFileSizeEx(file.get(),&length)) return;
    if (length.QuadPart>1024*1024) SetEndOfFile(file.get());
    else SetFilePointerEx(file.get(),{},nullptr,FILE_END);
    SYSTEMTIME t{};
    GetLocalTime(&t);
    char stamp[64]{};
    sprintf_s(stamp,"%04u-%02u-%02u %02u:%02u:%02u.%03u ",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,t.wMilliseconds);
    const auto line=stamp+origin+" | "+msg+"\r\n";
    DWORD written=0;
    WriteFile(file.get(),line.data(),static_cast<DWORD>(line.size()),&written,nullptr);
}

int dispatchService() {
    SERVICE_TABLE_ENTRYW table[]={{const_cast<wchar_t*>(serviceName),serviceMain},{nullptr,nullptr}};
    if (!StartServiceCtrlDispatcherW(table)) failWin("Cannot connect to service manager");
    return 0;
}
} // namespace aic

