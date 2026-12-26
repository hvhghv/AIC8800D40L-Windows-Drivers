#pragma once

#include <cstdint>
#include <vector>

namespace aic {

using Bytes = std::vector<std::uint8_t>;

struct Transport {
    virtual void send(const Bytes& packet) = 0;
    virtual Bytes receive() = 0;
    virtual ~Transport() = default;
};

// Caller verifies the complete gtxaspec USB U02 IPC bundle and selects a unique boot device.
// The five files are concatenated as table, ADID, patch, ext0, FMAC.
// Returns after submitting the RAM boot request. The caller checks re-enumeration.
void upload(Transport& transport, const Bytes& image);

} // namespace aic
