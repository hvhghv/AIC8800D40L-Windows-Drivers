#pragma once

#include "rom.hpp"
#include <windows.h>
#include <memory>
#include <functional>

namespace aic {
// Resolve the system UsbDk runtime without opening or redirecting any device.
void checkUsbDk();

// The caller verifies the live PnP instance before opening and owns the optional
// cancellation event for the lifetime of the returned transport.
std::unique_ptr<Transport> openBoard(HANDLE cancel, const std::function<void()>& recheck);
} // namespace aic
