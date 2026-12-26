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

// An unknown path cannot prove the device moved. Retain the short guard then.
inline bool retryBlocked(ULONGLONG last, ULONGLONG now, std::wstring_view previous,
                         std::wstring_view current) {
    return last && now >= last && now - last < 60 &&
           (previous.empty() || current.empty() || previous == current);
}
} // namespace aic
