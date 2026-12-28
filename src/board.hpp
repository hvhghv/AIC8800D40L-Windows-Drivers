#pragma once

#include "app.hpp"
#include <array>
#include <cstddef>
#include <cwchar>
#include <string_view>

namespace aic {
// UsbDkHelper x64 device list layout (UsbDkData.h).
struct DeviceId {
    wchar_t device[200];
    wchar_t instance[200];
};
struct Info {
    DeviceId id;
    ULONG64 filter, port, speed;
    std::array<unsigned char, 18> descriptor;
};
static_assert(sizeof(void*) == 8 && sizeof(Info) == 848 && offsetof(Info, descriptor) == 824);

// A bus or port number can change on every insertion. Redirect only a unique
// matching boot device, then verify the chip in upload() before writing RAM.
inline DeviceId selectBootDevice(const Info* list, ULONG count) {
    constexpr wchar_t serial[] = L"20220103";
    constexpr std::array<unsigned char, 18> expected{
        0x12, 0x01, 0x00, 0x02, 0, 0, 0, 0x40, 0x9c, 0xa6, 0x80, 0x8d, 0, 1, 1, 2, 3, 1
    };
    const Info* board = nullptr;
    for (ULONG i = 0; i < count; ++i) {
        if (_wcsnicmp(list[i].id.device, hardwareId, _countof(hardwareId)) != 0) continue;
        if (board) throw std::runtime_error("Multiple A69C:8D80 devices, refusing ambiguous selection");
        board = &list[i];
    }
    if (!board) throw std::runtime_error("UsbDk did not find A69C:8D80");
    if (std::wcsncmp(board->id.instance, serial, _countof(serial)) != 0 ||
        board->speed != 3 || board->descriptor != expected)
        throw std::runtime_error("Unexpected A69C:8D80 serial, speed or device descriptor");
    return board->id;
}

// Composite parents have a backslash immediately after the PID. A second
// device with the same serial may have a Windows-generated instance suffix.
enum class Kind { Other, Boot, Aic, Branded };

template<size_t N>
inline bool instanceOf(const wchar_t* id, const wchar_t (&prefix)[N]) {
    return !_wcsnicmp(id, prefix, N - 1) && id[N - 1];
}

inline Kind parentKind(const wchar_t* id) {
    if (instanceOf(id, L"USB\\VID_A69C&PID_8D80\\")) return Kind::Boot;
    if (instanceOf(id, L"USB\\VID_A69C&PID_8D81\\")) return Kind::Aic;
    if (instanceOf(id, L"USB\\VID_368B&PID_8D81\\")) return Kind::Branded;
    return Kind::Other;
}

inline bool runtimeParentId(const wchar_t* id) {
    const auto kind = parentKind(id);
    return kind == Kind::Aic || kind == Kind::Branded;
}

inline bool samePort(std::wstring_view first, std::wstring_view second) {
    return !first.empty() && first == second;
}

inline bool uploadedDevice(Kind kind, std::wstring_view boot, std::wstring_view runtime) {
    return kind == Kind::Aic && samePort(boot, runtime);
}

// A MAC identifies the already running *commercial* peer. The C7 board
// has no WLAN address until after the upload. Zero means single-board mode.
inline bool validMac(ULONGLONG mac) {
    return mac && mac <= 0xffffffffffffULL && !(mac & 0x010000000000ULL);
}

inline bool peerAllowed(ULONGLONG expected, size_t count, Kind kind, ULONGLONG actual) {
    if (expected) return count == 1 && validMac(expected) && actual == expected;
    // A distinct branded VID cannot have been produced by the C7 image.
    return !count || (count == 1 && kind == Kind::Branded);
}

inline bool distinctPair(ULONGLONG registered, ULONGLONG peer, ULONGLONG board) {
    return validMac(registered) && registered == peer && validMac(board) && board != peer;
}

// Restart the grace interval after a move, change of devnode or ambiguous
// enumeration. A transient duplicate never authorizes a redirect.
struct BootWindow {
    std::wstring path;
    ULONG node = 0;
    ULONGLONG since = 0;
    bool ready(ULONGLONG now, size_t count, ULONG current, const std::wstring& port) {
        if (count != 1 || !current || port.empty()) {
            path.clear();
            return false;
        }
        if (current != node || !samePort(path, port)) {
            path = port;
            node = current;
            since = now;
            return false;
        }
        return now >= since && now - since >= 6000;
    }
};

// An unknown path cannot prove the device moved. Retain the short guard then.
inline bool retryBlocked(ULONGLONG last, ULONGLONG now, std::wstring_view previous,
                         std::wstring_view current) {
    return last && now >= last && now - last < 60 &&
           (previous.empty() || current.empty() || previous == current);
}
} // namespace aic
