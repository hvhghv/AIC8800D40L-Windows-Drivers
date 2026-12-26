#include "app.hpp"
#include "board.hpp"
#include "usb.hpp"
#include <objbase.h>
#include <cfgmgr32.h>
#include <wlanapi.h>
#include <bcrypt.h>
#include <array>
#include <algorithm>
#include <cstring>
#include <string>
#include <cwchar>

namespace aic {
namespace {
constexpr wchar_t bootId[] = L"USB\\VID_A69C&PID_8D80\\20220103";
constexpr wchar_t runtimeId[] = L"USB\\VID_A69C&PID_8D81\\20220103";
constexpr wchar_t oldWifiId[] = L"USB\\VID_A69C&PID_8D83\\20220103";
constexpr wchar_t wifiChild[] = L"USB\\VID_A69C&PID_8D81&MI_02\\";

// Only live nodes with the full VID, PID and serial count. The serial alone
// is shared with other adapters.
bool target(const wchar_t* id, DEVINST& node) {
    return CM_Locate_DevNodeW(&node, const_cast<wchar_t*>(id), CM_LOCATE_DEVNODE_NORMAL) == CR_SUCCESS;
}

// First path in the MULTI_SZ. Only used for diagnostics and retry suppression.
constexpr size_t locationCapacity = 1024;
std::wstring location(DEVINST node) {
    wchar_t paths[locationCapacity]{};
    ULONG size = sizeof(paths);
    if (CM_Get_DevNode_Registry_PropertyW(node, CM_DRP_LOCATION_PATHS, nullptr, paths, &size, 0)
        != CR_SUCCESS) return {};
    return {paths, wcsnlen_s(paths, _countof(paths))};
}

bool bootPresent() {
    DEVINST node{};
    return target(bootId, node);
}

bool wifiPresent() {
    DEVINST node{};
    return target(runtimeId, node);
}

// A composite device owns the serial number and hub port. Its MI_02 child
// owns the network GUID. The child's instance suffix is assigned by Windows.
bool findWifiInterface(DEVINST& node) {
    DEVINST parent{}, child{};
    if (!target(runtimeId, parent) || CM_Get_Child(&child, parent, 0) != CR_SUCCESS)
        return false;
    for (;;) {
        wchar_t id[MAX_DEVICE_ID_LEN]{};
        if (CM_Get_Device_IDW(child, id, MAX_DEVICE_ID_LEN, 0) == CR_SUCCESS &&
            _wcsnicmp(id, wifiChild, _countof(wifiChild) - 1) == 0) {
            node = child;
            return true;
        }
        DEVINST next{};
        if (CM_Get_Sibling(&next, child, 0) != CR_SUCCESS) return false;
        child = next;
    }
}

// A PnP status of 0 alone did not prove that Windows had registered the
// Wi-Fi interface. Match the NDIS GUID against the native WLAN service.
std::string wlan() {
    DEVINST node{};
    ULONG status = 0, problem = 0;
    if (!findWifiInterface(node) ||
        CM_Get_DevNode_Status(&status, &problem, node, 0) != CR_SUCCESS ||
        !(status & DN_STARTED) || problem) return {};
    HKEY raw = nullptr;
    if (CM_Open_DevNode_Key(node, KEY_QUERY_VALUE, 0, RegDisposition_OpenExisting,
                           &raw, CM_REGISTRY_SOFTWARE) != CR_SUCCESS) return {};
    std::unique_ptr<std::remove_pointer_t<HKEY>, decltype(&RegCloseKey)> key(raw, RegCloseKey);
    wchar_t guidText[80]{};
    DWORD size = sizeof(guidText);
    if (RegGetValueW(raw, nullptr, L"NetCfgInstanceId", RRF_RT_REG_SZ, nullptr, guidText, &size))
        return {};
    GUID guid{};
    if (FAILED(CLSIDFromString(guidText, &guid))) return {};
    DWORD version = 0;
    HANDLE client = nullptr;
    if (WlanOpenHandle(2, nullptr, &version, &client)) return {};
    PWLAN_INTERFACE_INFO_LIST list = nullptr;
    std::wstring description;
    if (!WlanEnumInterfaces(client, nullptr, &list)) {
        for (DWORD i=0; i<list->dwNumberOfItems; ++i) {
            const auto& info = list->InterfaceInfo[i];
            if (IsEqualGUID(info.InterfaceGuid, guid)) {
                description = info.strInterfaceDescription;
                break;
            }
        }
        WlanFreeMemory(list);
    }
    WlanCloseHandle(client, nullptr);
    if (description.empty()) return {};
    return utf8(description) + " " + utf8(guidText);
}

void pauseFor(HANDLE cancel, DWORD delay) {
    if (WaitForSingleObject(cancel, delay) != WAIT_TIMEOUT)
        throw std::runtime_error("Cancelled");
}

ULONGLONG nowSeconds() {
    FILETIME time{};
    GetSystemTimeAsFileTime(&time);
    return ((static_cast<ULONGLONG>(time.dwHighDateTime)<<32) | time.dwLowDateTime)/10000000;
}

// The redirection itself can cause a second arrival. Suppress a failure loop,
// but do not make a successful upload block the next real power cycle.
bool coolingDown(const std::wstring& path) {
    ULONGLONG last{};
    DWORD n = sizeof(last);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, stateKey, L"PendingSince", RRF_RT_REG_QWORD,
                     nullptr, &last, &n) || !last) return false;
    wchar_t previous[locationCapacity]{};
    n = sizeof(previous);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, stateKey, L"PendingLocation", RRF_RT_REG_SZ,
                     nullptr, previous, &n)) previous[0] = 0;
    return retryBlocked(last, nowSeconds(), previous, path);
}

void mark(ULONGLONG time, const std::wstring& path = {}) {
    if (time) {
        const DWORD bytes = static_cast<DWORD>((path.size() + 1) * sizeof(wchar_t));
        const LSTATUS result = RegSetKeyValueW(HKEY_LOCAL_MACHINE, stateKey, L"PendingLocation",
                                               REG_SZ, path.c_str(), bytes);
        if (result != ERROR_SUCCESS) failWin("Cannot save retry location", result);
    }
    const LSTATUS err = RegSetKeyValueW(HKEY_LOCAL_MACHINE, stateKey, L"PendingSince",
                                        REG_QWORD, &time, sizeof(time));
    if (err != ERROR_SUCCESS) failWin("Cannot save retry guard", err);
}
} // namespace

Bytes firmware() {
    HRSRC info = FindResourceW(nullptr, MAKEINTRESOURCEW(101), RT_RCDATA);
    constexpr DWORD bundleSize = 384668;
    if (!info || SizeofResource(nullptr, info) != bundleSize)
        throw std::runtime_error("Missing or incorrect firmware resource");
    const HGLOBAL handle = LoadResource(nullptr, info);
    const auto* loaded = handle ? static_cast<const std::uint8_t*>(LockResource(handle)) : nullptr;
    if (!loaded) failWin("Cannot read firmware resource");
    Bytes image(loaded, loaded + bundleSize);
    constexpr std::array<UCHAR, 32> expected{
        0x11,0xb9,0x3e,0x8e,0xe5,0x26,0x04,0x19,0x5d,0xd8,0x30,0x8b,0x40,0xfa,0x08,0x09,
        0x8e,0x01,0xf9,0x02,0x87,0xcf,0xaa,0xc3,0x6b,0xca,0x0a,0xf9,0xd0,0xe8,0xa3,0xdd};
    std::array<UCHAR, 32> digest{};
    BCRYPT_ALG_HANDLE algo = nullptr;
    if (BCryptOpenAlgorithmProvider(&algo, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        throw std::runtime_error("Cannot open Windows SHA-256 provider");
    const auto result = BCryptHash(algo, nullptr, 0, image.data(), static_cast<ULONG>(image.size()),
                                   digest.data(), static_cast<ULONG>(digest.size()));
    BCryptCloseAlgorithmProvider(algo, 0);
    if (result < 0 || digest != expected) throw std::runtime_error("Firmware SHA-256 mismatch");
    return image;
}

void prerequisites() {
    (void)firmware();
    checkUsbDk();
}

std::string deviceStatus() {
    if (wifiPresent()) {
        const auto live = wlan();
        return live.empty() ? "8D81 present, MI_02 WLAN not ready" : "8D81 MI_02 WLAN ready: " + live;
    }
    DEVINST previous{};
    if (target(oldWifiId, previous)) return "Previous 8D83 firmware active. Reconnect the board to load gtxaspec U02 IPC.";
    return bootPresent() ? "8D80 bootloader present" : "No matching AIC board on any USB port";
}

int runOnce(HANDLE cancel, bool automatic) {
    // Keep the historic mutex name so older portable copies cannot run concurrently.
    Handle lock(CreateMutexW(nullptr, FALSE, L"Global\\AIC8800Loader-C7-USB7-4"), CloseHandle);
    if (!lock) failWin("Cannot create loader mutex");
    const DWORD wait = WaitForSingleObject(lock.get(), 0);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED)
        throw std::runtime_error("Another loader instance is busy");
    struct Unlock { HANDLE m; ~Unlock() { ReleaseMutex(m); } } unlock{lock.get()};

    bool loaded = false;
    if (automatic && !bootPresent() && !wifiPresent()) {
        for (int i=0; i<10 && !bootPresent() && !wifiPresent(); ++i) pauseFor(cancel, 200);
    }
    if (bootPresent() && !wifiPresent()) {
        // First let the signed loader complete its own initialization.
        pauseFor(cancel, 2300);
        DEVINST node{};
        if (target(bootId, node) && !wifiPresent()) {
            const auto path = location(node);
            report("8D80 detected | " + (path.empty() ? "unknown" : utf8(path)));
            if (automatic && coolingDown(path)) {
                report("Suppressed repeat within 60s of unsuccessful attempt");
                return 3;
            }
            const auto image = firmware();
            if (automatic) mark(nowSeconds(), path);
            {
                if (!bootPresent() || wifiPresent()) throw std::runtime_error("USB state changed before redirect");
                auto transport = openBoard(cancel);
                upload(*transport, image);
                // Let the ROM disconnect before relinquishing the UsbDk handle.
                Sleep(1500);
            }
            loaded = true;
            report("C7 verified, gtxaspec U02 IPC: 376 blocks transferred and RAM checked. Waiting for 8D81 MI_02 WLAN");
        }
    }
    if (!loaded && !wifiPresent()) {
        report("Skipped: " + deviceStatus());
        return 2;
    }
    // Windows can register the network device well before WlanSvc exposes its GUID.
    // On a firmware change we observed a delay of about 50 seconds.
    constexpr DWORD wlanTimeoutSeconds = 90;
    const auto deadline = GetTickCount64() + wlanTimeoutSeconds * 1000ULL;
    bool seenRuntime = false;
    do {
        if (wifiPresent()) seenRuntime = true;
        else if (seenRuntime && bootPresent())
            throw std::runtime_error("Board returned to 8D80 while waiting for WLAN");
        const auto live = wlan();
        if (!live.empty()) {
            if (automatic) mark(0);
            report(std::string(loaded ? "Loaded" : "Already ready, skipped upload") +
                   " | 8D81 MI_02 WLAN: " + live);
            return 0;
        }
        pauseFor(cancel, 500);
    } while (GetTickCount64() < deadline);
    throw std::runtime_error("8D81 MI_02 WLAN not confirmed within " +
                             std::to_string(wlanTimeoutSeconds) + " seconds: " + deviceStatus());
}
} // namespace aic


