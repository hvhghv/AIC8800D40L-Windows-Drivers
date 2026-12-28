#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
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
#include <vector>

namespace aic {
namespace {
constexpr wchar_t bootId[] = L"USB\\VID_A69C&PID_8D80\\20220103";
constexpr wchar_t oldWifiId[] = L"USB\\VID_A69C&PID_8D83\\20220103";
struct Parent {
    DEVINST node;
    Kind kind;
    std::wstring path;
    bool exactBoot;
};

struct Snapshot {
    std::vector<Parent> boots;
    std::vector<Parent> runtime;
};

// Resolve only live nodes; the original strict boot instance is unchanged.
bool target(const wchar_t* id, DEVINST& node) {
    return CM_Locate_DevNodeW(&node, const_cast<wchar_t*>(id), CM_LOCATE_DEVNODE_NORMAL) == CR_SUCCESS;
}

// The first location path identifies the physical port across re-enumeration.
constexpr size_t locationCapacity = 1024;
std::wstring location(DEVINST node) {
    wchar_t paths[locationCapacity]{};
    ULONG size = sizeof(paths);
    if (CM_Get_DevNode_Registry_PropertyW(node, CM_DRP_LOCATION_PATHS, nullptr, paths, &size, 0)
        != CR_SUCCESS) return {};
    return {paths, wcsnlen_s(paths, _countof(paths))};
}

Snapshot devices() {
    wchar_t usb[] = L"USB";
    constexpr ULONG flags = CM_GETIDLIST_FILTER_ENUMERATOR | CM_GETIDLIST_FILTER_PRESENT;
    // A USB arrival between the size query and the list query can grow MULTI_SZ.
    for (int attempt = 0; attempt < 4; ++attempt) {
        ULONG size = 0;
        if (CM_Get_Device_ID_List_SizeW(&size, usb, flags) != CR_SUCCESS || !size)
            throw std::runtime_error("Unable to size USB device list");
        std::vector<wchar_t> ids(static_cast<size_t>(size) + 1);
        const auto rc = CM_Get_Device_ID_ListW(usb, ids.data(), size, flags);
        if (rc == CR_BUFFER_SMALL) continue;
        if (rc != CR_SUCCESS) throw std::runtime_error("USB enumeration failed");
        Snapshot result;
        for (auto id = ids.data(); *id; id += std::wcslen(id) + 1) {
            DEVINST node{};
            const auto kind = parentKind(id);
            if (kind == Kind::Other || !target(id, node)) continue;
            auto& nodes = kind == Kind::Boot ? result.boots : result.runtime;
            nodes.push_back({node, kind, location(node), !_wcsicmp(id, bootId)});
        }
        return result;
    }
    throw std::runtime_error("USB topology kept changing");
}

// A composite device owns the hub port. Its MI_02 child owns the network GUID.
bool findWifiInterface(const Parent& parent, DEVINST& node) {
    DEVINST child{};
    if (CM_Get_Child(&child, parent.node, 0) != CR_SUCCESS) return false;
    for (;;) {
        wchar_t id[MAX_DEVICE_ID_LEN]{};
        if (CM_Get_Device_IDW(child, id, MAX_DEVICE_ID_LEN, 0) == CR_SUCCESS &&
            (parent.kind == Kind::Aic ? instanceOf(id, L"USB\\VID_A69C&PID_8D81&MI_02\\")
                                     : instanceOf(id, L"USB\\VID_368B&PID_8D81&MI_02\\"))) {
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
std::string wlan(const Parent& parent, ULONGLONG* mac = nullptr) {
    DEVINST node{};
    ULONG status = 0, problem = 0;
    if (!findWifiInterface(parent, node) ||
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
    if (mac) {
        MIB_IF_ROW2 row{};
        if (ConvertInterfaceGuidToLuid(&guid, &row.InterfaceLuid) != NO_ERROR ||
            GetIfEntry2(&row) != NO_ERROR || row.PhysicalAddressLength != 6) return {};
        ULONGLONG address = 0;
        for (size_t i = 0; i < 6; ++i) address = (address << 8) | row.PermanentPhysicalAddress[i];
        if (!validMac(address)) return {};
        *mac = address;
    }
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

ULONGLONG registeredPeer() {
    ULONGLONG value{};
    DWORD bytes = sizeof(value);
    const auto rc = RegGetValueW(HKEY_LOCAL_MACHINE, stateKey, L"CommercialMac",
                                 RRF_RT_REG_QWORD, nullptr, &value, &bytes);
    if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND) return 0;
    if (rc != ERROR_SUCCESS) failWin("Cannot read commercial adapter registration", rc);
    if (!validMac(value)) throw std::runtime_error("Invalid commercial adapter registration");
    return value;
}

ULONGLONG commercialPeer() {
    const auto list = devices();
    ULONGLONG mac = 0;
    if (!list.boots.empty() || list.runtime.size() != 1 || list.runtime.front().path.empty() ||
        wlan(list.runtime.front(), &mac).empty())
        throw std::runtime_error("Connect only the working commercial WLAN adapter before dual setup");
    return mac;
}

std::string deviceStatus() {
    std::string result;
    const auto list = devices();
    const auto enrolled = registeredPeer();
    bool foundPeer = false;
    for (const auto& boot : list.boots) {
        if (!result.empty()) result += '\n';
        result += "8D80 bootloader present | " + utf8(boot.path);
        if (!boot.exactBoot) result += " (unexpected instance)";
    }
    for (const auto& parent : list.runtime) {
        if (!result.empty()) result += '\n';
        const auto live = wlan(parent);
        if (enrolled && !live.empty()) {
            ULONGLONG mac = 0;
            if (!wlan(parent, &mac).empty() && mac == enrolled) foundPeer = true;
        }
        result += live.empty() ? "8D81 present, MI_02 WLAN not ready" : "8D81 MI_02 WLAN ready: " + live;
        result += " | " + utf8(parent.path);
    }
    if (enrolled) {
        if (!result.empty()) result += '\n';
        result += foundPeer ? "Registered peer: online" : "Registered peer: missing or not ready";
    }
    if (!result.empty()) return result;
    DEVINST node{};
    if (target(oldWifiId, node)) return "Previous 8D83 firmware active. Reconnect the board to load gtxaspec U02 IPC.";
    return "No matching AIC board on any USB port";
}

namespace {
bool peerReady(const Snapshot& list, ULONGLONG expected, const std::wstring& path) {
    if (list.runtime.empty()) return !expected;
    const auto& peer = list.runtime.front();
    if (list.runtime.size() != 1 || peer.path.empty() || samePort(path, peer.path)) return false;
    ULONGLONG mac = 0;
    if (expected && wlan(peer, &mac).empty()) return false;
    return peerAllowed(expected, list.runtime.size(), peer.kind, mac);
}

// Only a single, continuously present ROM on a known path is eligible.
// Let a second ROM finish its native transition, then start a fresh grace period.
bool waitForBoard(HANDLE cancel, bool automatic, ULONGLONG peer, BootWindow& window) {
    const auto start = GetTickCount64();
    const auto deadline = start + 20000;
    bool detected = false;
    for (;;) {
        const auto list = devices();
        const auto now = GetTickCount64();
        if (list.boots.empty()) {
            if (detected) {
                report("Skipped: 8D80 switched or disconnected during native loading");
                return false;
            }
            if (!automatic || now - start >= 2000) {
                // No upload took place. Do not credit the arrival to an unrelated WLAN.
                report("Skipped: No waiting 8D80 | runtime adapters: " + std::to_string(list.runtime.size()));
                return false;
            }
        } else {
            const auto& boot = list.boots.front();
            if (!detected || (list.boots.size() == 1 && !samePort(window.path, boot.path) &&
                              !boot.path.empty() && boot.exactBoot))
                report("8D80 detected | " + utf8(boot.path));
            detected = true;
            if (window.ready(now, list.boots.size(), boot.exactBoot ? boot.node : 0, boot.path)) {
                if (peerReady(list, peer, window.path)) return true;
                if (!peer) {
                    report("Skipped: ambiguous existing WLAN. Register the commercial card with Install-Dual.bat");
                    return false;
                }
            }
        }
        if (now >= deadline) {
            report("Skipped: missing registered commercial WLAN, multiple 8D80 devices or unstable boot identity");
            return false;
        }
        pauseFor(cancel, 250);
    }
}
} // namespace

int runOnce(HANDLE cancel, bool automatic, ULONGLONG manualPeer) {
    // Keep the historic mutex name so older portable copies cannot run concurrently.
    Handle lock(CreateMutexW(nullptr, FALSE, L"Global\\AIC8800Loader-C7-USB7-4"), CloseHandle);
    if (!lock) failWin("Cannot create loader mutex");
    const DWORD wait = WaitForSingleObject(lock.get(), 0);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED)
        throw std::runtime_error("Another loader instance is busy");
    struct Unlock { HANDLE m; ~Unlock() { ReleaseMutex(m); } } unlock{lock.get()};

    const auto saved = registeredPeer();
    if (saved && manualPeer && saved != manualPeer)
        throw std::runtime_error("Commercial adapter does not match the registered one");
    const auto peer = saved ? saved : manualPeer;
    BootWindow window;
    if (!waitForBoard(cancel, automatic, peer, window)) return 2;
    const auto& path = window.path;
    if (automatic && coolingDown(path)) {
        report("Suppressed repeat within 60s of unsuccessful attempt");
        return 3;
    }
    const auto image = firmware();
    const auto recheck = [&] {
        const auto list = devices();
        if (registeredPeer() != saved || list.boots.size() != 1 || !list.boots.front().exactBoot ||
            list.boots.front().node != window.node || !samePort(path, list.boots.front().path) ||
            !peerReady(list, peer, path))
            throw std::runtime_error("USB identity or commercial peer changed before redirect");
    };
    recheck();
    if (automatic) mark(nowSeconds(), path);
    {
        auto transport = openBoard(cancel, recheck);
        upload(*transport, image);
        Sleep(1500);
    }
    report("C7 verified, gtxaspec U02 IPC: 376 blocks transferred and RAM checked. Waiting for 8D81 MI_02 WLAN");
    constexpr DWORD wlanTimeoutSeconds = 90;
    const auto deadline = GetTickCount64() + wlanTimeoutSeconds * 1000ULL;
    bool seenRuntime = false;
    bool boardReady = false;
    do {
        const auto list = devices();
        for (const auto& parent : list.runtime) {
            if (!uploadedDevice(parent.kind, path, parent.path)) continue;
            seenRuntime = true;
            const auto live = wlan(parent);
            if (live.empty() || !samePort(path, location(parent.node))) continue;
            boardReady = true;
            if (peer) {
                // The shared Wi-Fi driver may reconfigure the first adapter
                // while binding the second. Confirm both are still distinct.
                if (list.runtime.size() != 2 || !list.boots.empty()) continue;
                const auto& other = list.runtime[parent.node == list.runtime[0].node ? 1 : 0];
                ULONGLONG peerMac = 0, boardMac = 0;
                if (other.path.empty() || samePort(path, other.path) ||
                    wlan(other, &peerMac).empty() || wlan(parent, &boardMac).empty() ||
                    !distinctPair(peer, peerMac, boardMac) || !samePort(path, location(parent.node)))
                    continue;
                report("Registered commercial WLAN also ready | " + utf8(other.path));
            }
            if (automatic) mark(0);
            report("Loaded | 8D81 MI_02 WLAN: " + live + " | " + utf8(path));
            return 0;
        }
        for (const auto& boot : list.boots) {
            if (seenRuntime && samePort(path, boot.path))
                throw std::runtime_error("Board returned to 8D80 while waiting for WLAN");
        }
        pauseFor(cancel, 500);
    } while (GetTickCount64() < deadline);
    if (peer && boardReady)
        throw std::runtime_error("C7 WLAN appeared but two distinct adapters including the registered peer were not confirmed");
    throw std::runtime_error("8D81 MI_02 WLAN not confirmed within " +
                             std::to_string(wlanTimeoutSeconds) + " seconds: " + deviceStatus());
}
} // namespace aic
