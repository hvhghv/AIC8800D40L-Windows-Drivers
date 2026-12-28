#include "usb.hpp"
#include "board.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <cwchar>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace aic {
namespace {
// UsbDkHelper x64 C ABI (UsbDkData.h and UsbDkHelper.h). No driver install
// functions are imported. The redirector system handle belongs to UsbDk.
struct Request {
    ULONG64 endpoint;
    void* buffer;
    ULONG64 length, type, isoCount;
    void* isoPackets;
    ULONG64 transferred, status;
    void* isoResults;
};
static_assert(sizeof(Request) == 72 && offsetof(Request, transferred) == 48);

[[noreturn]] void fail(const char* message, DWORD code = GetLastError()) {
    throw std::runtime_error(std::string(message) + " (Windows error " + std::to_string(code) + ")");
}

using Module = std::unique_ptr<std::remove_pointer_t<HMODULE>, decltype(&FreeLibrary)>;
Module loadRuntime() {
    wchar_t dir[MAX_PATH]{};
    const UINT len = GetSystemDirectoryW(dir, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) fail("Cannot locate System32");
    const auto path = std::wstring(dir, len) + L"\\UsbDkHelper.dll";
    Module dll(LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32), FreeLibrary);
    if (!dll) fail("Cannot load System32\\UsbDkHelper.dll (x64)");
    return dll;
}

struct Api {
    Module dll = loadRuntime();

    template<class T> T lookup(const char* name) const {
        const FARPROC proc = GetProcAddress(dll.get(), name);
        if (!proc) throw std::runtime_error(std::string("Missing UsbDk export: ") + name);
        T function;
        static_assert(sizeof(function) == sizeof(proc));
        std::memcpy(&function, &proc, sizeof(proc));
        return function;
    }

    using Pipe = int (*)(HANDLE, Request*, OVERLAPPED*);
    using Release = void (*)(Info*);
    using Stop = BOOL (*)(HANDLE);
    BOOL (*list)(Info**, ULONG*) = lookup<decltype(list)>("UsbDk_GetDevicesList");
    Release release = lookup<Release>("UsbDk_ReleaseDevicesList");
    HANDLE (*start)(DeviceId*) = lookup<decltype(start)>("UsbDk_StartRedirect");
    Stop stop = lookup<Stop>("UsbDk_StopRedirect");
    HANDLE (*system)(HANDLE) = lookup<decltype(system)>("UsbDk_GetRedirectorSystemHandle");
    BOOL (*abortPipe)(HANDLE, ULONG64) = lookup<decltype(abortPipe)>("UsbDk_AbortPipe");
    Pipe read = lookup<Pipe>("UsbDk_ReadPipe");
    Pipe write = lookup<Pipe>("UsbDk_WritePipe");
};

DeviceId selectBoard(const Api& api) {
    Info* list = nullptr;
    ULONG count = 0;
    if (!api.list(&list, &count)) fail("UsbDk device enumeration failed");
    std::unique_ptr<Info, Api::Release> release(list, api.release);
    if (!list) throw std::runtime_error("No USB devices reported by UsbDk");

    return selectBootDevice(list, count);
}

// Keep the data, UsbDk request and OVERLAPPED alive together until the driver
// has completed the operation, including on cancellation or physical removal.
struct Io {
    std::unique_ptr<void, decltype(&CloseHandle)> event{
        CreateEventW(nullptr, TRUE, FALSE, nullptr), CloseHandle};
    OVERLAPPED ov{};
    Request req{};
    std::array<std::uint8_t, 2048> data{};
    Io() {
        if (!event) fail("Cannot allocate USB completion event");
        ov.hEvent = event.get();
    }
};

void CALLBACK retire(PTP_CALLBACK_INSTANCE, void* context, PTP_WAIT wait, TP_WAIT_RESULT) {
    delete static_cast<Io*>(context);
    CloseThreadpoolWait(wait);
}

class UsbTransport final : public Transport {
    Api api_;
    std::unique_ptr<void, Api::Stop> redirect_{nullptr, api_.stop};
    HANDLE native_ = nullptr;
    HANDLE cancel_;
    const ULONGLONG deadline_ = GetTickCount64() + 25000;

    DWORD remaining() const {
        if (cancel_ && WaitForSingleObject(cancel_, 0) != WAIT_TIMEOUT)
            throw std::runtime_error("USB upload cancelled");
        const auto now = GetTickCount64();
        if (now >= deadline_) throw std::runtime_error("USB upload deadline expired");
        return static_cast<DWORD>(deadline_ - now);
    }

    void await(std::unique_ptr<Io>& io, DWORD timeout) {
        const HANDLE handles[] = {io->event.get(), cancel_};
        const DWORD rc = WaitForMultipleObjects(cancel_ ? 2 : 1, handles, FALSE, timeout);
        DWORD bytes = 0;
        if (rc == WAIT_OBJECT_0) {
            if (!GetOverlappedResult(native_, &io->ov, &bytes, FALSE))
                fail("UsbDk asynchronous transfer failed");
            return;
        }
        const DWORD error = GetLastError();
        CancelIoEx(native_, &io->ov);
        api_.abortPipe(redirect_.get(), io->req.endpoint);
        if (WaitForSingleObject(io->event.get(), 2500) == WAIT_OBJECT_0) {
            GetOverlappedResult(native_, &io->ov, &bytes, FALSE);
        } else {
            // Never free a kernel-owned buffer on a stalled driver. In the
            // exceptional case of pool exhaustion, keep it until process exit.
            Io* pending = io.release();
            if (PTP_WAIT waiter = CreateThreadpoolWait(retire, pending, nullptr))
                SetThreadpoolWait(waiter, pending->event.get(), nullptr);
        }
        if (rc == WAIT_FAILED) fail("USB completion wait failed", error);
        throw std::runtime_error(rc == WAIT_TIMEOUT ? "USB transfer timed out" : "USB upload cancelled");
    }

    Bytes transfer(const Bytes* out) {
        auto io = std::make_unique<Io>();
        auto& req = io->req;
        req.endpoint = out ? 0x01 : 0x82;
        req.buffer = io->data.data();
        req.length = out ? out->size() : io->data.size();
        req.type = 1; // BulkTransferType
        if (out) {
            if (out->empty() || out->size() > io->data.size())
                throw std::runtime_error("Invalid outgoing USB request size");
            std::memcpy(req.buffer, out->data(), out->size());
        }
        const DWORD timeout = (std::min)(remaining(), DWORD{2500});
        const auto pipe = out ? api_.write : api_.read;
        const int rc = pipe(redirect_.get(), &req, &io->ov);
        if (rc == 2) await(io, timeout);
        else if (rc != 1) fail(out ? "UsbDk bulk OUT failed" : "UsbDk bulk IN failed");

        if (req.status || !req.transferred || req.transferred > req.length ||
            (out && req.transferred != req.length)) {
            throw std::runtime_error("UsbDk transfer error on endpoint " + std::to_string(req.endpoint) +
                ", status " + std::to_string(req.status) + ", bytes " + std::to_string(req.transferred));
        }
        if (out) return {};
        return Bytes(io->data.data(), io->data.data() + req.transferred);
    }

public:
    UsbTransport(HANDLE cancel, const std::function<void()>& recheck) : cancel_(cancel) {
        remaining();
        auto id = selectBoard(api_);
        recheck(); // Revalidate PnP ownership after UsbDk enumeration, before redirect.
        remaining();
        HANDLE redirect = api_.start(&id);
        if (!redirect || redirect == INVALID_HANDLE_VALUE) fail("UsbDk redirect failed");
        redirect_.reset(redirect);
        native_ = api_.system(redirect);
        if (!native_ || native_ == INVALID_HANDLE_VALUE) fail("UsbDk has no system handle");
    }
    void send(const Bytes& bytes) override { transfer(&bytes); }
    Bytes receive() override { return transfer(nullptr); }
};
} // namespace

void checkUsbDk() {
    (void)Api{};
}

std::unique_ptr<Transport> openBoard(HANDLE cancel, const std::function<void()>& recheck) {
    return std::make_unique<UsbTransport>(cancel, recheck);
}
} // namespace aic
