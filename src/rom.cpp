#include "rom.hpp"

#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <stdexcept>
#include <string>

#pragma comment(lib, "bcrypt.lib")

namespace aic {
namespace {
constexpr std::uint32_t chipRegister = 0x40500000;
constexpr std::uint32_t expectedChip = 0x73c78820;

// gtxaspec/aic8800-wifi at 3d00b53, USB/driver_fw/fw/aic8800D80. No destinations are
// selected from device responses or from unverified fields in the bundle.
struct Region {
    std::uint32_t address;
    std::uint32_t size;
};
constexpr std::uint32_t tableSize = 1176;
constexpr std::array<Region, 3> btRegions{{
    {0x201940, 1708}, {0x1e0000, 28240}, {0x20b43c, 11052}
}};
constexpr Region fmac{0x120000, 342492};
constexpr std::size_t fmacOffset = tableSize + btRegions[0].size + btRegions[1].size +
                                  btRegions[2].size;
static_assert(fmacOffset + fmac.size == 384668);
constexpr std::array<std::uint8_t, 12> descriptor{
    0x12, 0x01, 0x00, 0x02, 0xef, 0x02, 0x01, 0x40, 0x9c, 0xa6, 0x81, 0x8d};

struct Word {
    std::uint32_t address;
    std::uint32_t value;
};
constexpr std::uint32_t settings = 0x1735dc;
constexpr std::uint32_t header = 0x176000;
constexpr std::uint32_t patchBuffer = 0x17ed7c;
constexpr std::array<Word, 4> fmacHeader{{
    {0x1c, 0x06090101}, {0x198, settings}, {0x1a0, header}, {0x1a4, patchBuffer}
}};
// aic_compat_8800d80.c: normal USB settings and empty auxiliary patch slots.
constexpr std::array<Word, 14> configuration{{
    {header, 0x48435450}, {header + 8, 0x50544348}, {header + 4, patchBuffer}, {header + 12, 3},
    {patchBuffer, settings + 0xb4},      {patchBuffer + 4, 0xf3010000},
    {patchBuffer + 8, settings + 0x170}, {patchBuffer + 12, 0x1000a},
    {patchBuffer + 16, settings + 0x188}, {patchBuffer + 20, 1},
    {header + 48, 0}, {header + 52, 0}, {header + 56, 0}, {header + 60, 0}
}};

constexpr std::uint16_t readCommand = 0x400;
constexpr std::uint16_t writeCommand = 0x402;
constexpr std::uint16_t blockCommand = 0x40b;
constexpr std::uint16_t startCommand = 0x40d;
constexpr std::uint16_t blockSize = 1024;
constexpr std::size_t headerSize = 16;

std::uint16_t u16(const Bytes& b, std::size_t i) {
    return static_cast<std::uint16_t>(b[i] | (b[i + 1] << 8));
}

std::uint32_t u32(const Bytes& b, std::size_t i) {
    return u16(b, i) | (static_cast<std::uint32_t>(u16(b, i + 2)) << 16);
}

using PatchGroups = std::array<std::vector<Word>, 6>;

PatchGroups validateBundle(const Bytes& image) {
    if (image.size() != fmacOffset + fmac.size ||
        !std::equal(descriptor.begin(), descriptor.end(), image.begin() + fmacOffset + 85784)) {
        throw std::runtime_error("Expected the 384668-byte gtxaspec U02 IPC bundle (A69C:8D81)");
    }
    for (const auto& field : fmacHeader) {
        if (u32(image, fmacOffset + field.address) != field.value)
            throw std::runtime_error("Unexpected U02 IPC FMAC header");
    }

    // Pin the complete table, including every allowed address/value pair, before
    // deriving the write list. BCryptHash takes a mutable input buffer.
    constexpr std::array<UCHAR, 32> expected{
        0xfc,0x1c,0xb4,0x91,0x36,0xb8,0x40,0xec,0x60,0xf1,0x8d,0x36,0x3c,0xcd,0x82,0x62,
        0x1e,0xf0,0xf4,0x62,0xdb,0x71,0xcf,0x8b,0xc6,0x70,0xb8,0x55,0x25,0xe2,0xea,0xa8};
    Bytes table(image.begin(), image.begin() + tableSize);
    std::array<UCHAR, 32> digest{};
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, table.data(), tableSize,
                   digest.data(), static_cast<ULONG>(digest.size())) < 0 || digest != expected) {
        throw std::runtime_error("Unexpected U02 Bluetooth patch table");
    }

    // aicbluetooth.c: the last two PINF pairs describe the extension files.
    // The final group contains only a version string. Neither is a write list.
    constexpr std::array<std::size_t, 7> counts{6, 27, 48, 9, 3, 23, 8};
    constexpr std::array<std::uint32_t, 9> usbMode{
        1, 0xffffffff, 0, 5, 1, 1500000, 1, 0, 0x6f2f};
    PatchGroups groups;
    std::size_t pos = 16;
    for (std::size_t kind = 0; kind < counts.size(); ++kind) {
        if (pos + 24 + 8 * counts[kind] > tableSize ||
            u32(table, pos + 16) != kind || u32(table, pos + 20) != counts[kind]) {
            throw std::runtime_error("Invalid U02 patch group");
        }
        pos += 24;
        if (kind < groups.size()) {
            const auto entries = kind == 0 ? 4u : counts[kind];
            for (std::size_t i = 0; i < entries; ++i) {
                const auto address = u32(table, pos + 8 * i);
                const auto value = kind == 3 && i < usbMode.size()
                    ? usbMode[i] : u32(table, pos + 8 * i + 4);
                groups[kind].push_back({address, value});
            }
        }
        pos += 8 * counts[kind];
    }
    if (pos != tableSize) throw std::runtime_error("Incomplete U02 patch table");
    return groups;
}

void put16(Bytes& b, std::size_t i, std::uint16_t value) {
    b[i] = static_cast<std::uint8_t>(value);
    b[i + 1] = static_cast<std::uint8_t>(value >> 8);
}

void put32(Bytes& b, std::size_t i, std::uint32_t value) {
    put16(b, i, static_cast<std::uint16_t>(value));
    put16(b, i + 2, static_cast<std::uint16_t>(value >> 16));
}

// USB framing from gtxaspec/aic8800-wifi, aicbluetooth_cmds.c (aicwf_set_cmd_tx).
// The first length excludes the four-byte USB header but includes a dummy word.
Bytes request(std::uint16_t command, std::uint16_t payloadSize, std::uint32_t address) {
    Bytes packet(headerSize + payloadSize, 0);
    put16(packet, 0, static_cast<std::uint16_t>(payloadSize + 12));
    put16(packet, 2, 0x11);
    put16(packet, 8, command);
    put16(packet, 10, 1);  // TASK_DBG
    put16(packet, 12, 100); // DRV_TASK_ID
    put16(packet, 14, payloadSize);
    put32(packet, headerSize, address);
    return packet;
}

Bytes exchange(Transport& transport, const Bytes& packet, std::uint16_t replySize) {
    transport.send(packet);
    Bytes reply = transport.receive();
    // Responses may include USB padding beyond the reported parameter bytes.
    if (reply.size() < headerSize + replySize || (reply[2] & 0x7f) != 0x11 ||
        u16(reply, 4) != u16(packet, 8) + 1 || u16(reply, 10) != replySize) {
        throw std::runtime_error("Unexpected or incomplete AIC ROM confirmation");
    }
    return reply;
}

std::uint32_t readWord(Transport& transport, std::uint32_t address) {
    const Bytes reply = exchange(transport, request(readCommand, 4, address), 8);
    if (u32(reply, headerSize) != address) {
        throw std::runtime_error("AIC ROM replied for a different address");
    }
    return u32(reply, headerSize + 4);
}
void writeWord(Transport& transport, const Word& word) {
    Bytes packet = request(writeCommand, 8, word.address);
    put32(packet, headerSize + 4, word.value);
    if (u32(exchange(transport, packet, 8), headerSize) != word.address) {
        throw std::runtime_error("AIC ROM confirmed a different write address");
    }
}

void uploadRegion(Transport& transport, const Bytes& image, std::size_t source, Region region) {
    for (std::uint32_t offset = 0; offset < region.size; offset += blockSize) {
        // The last block also occupies 1024 bytes on the wire, with a short count.
        const auto count = (std::min<std::uint32_t>)(blockSize, region.size - offset);
        Bytes packet = request(blockCommand, 8 + blockSize, region.address + offset);
        put32(packet, headerSize + 4, count);
        std::copy_n(image.begin() + source + offset, count, packet.begin() + headerSize + 8);
        if (u32(exchange(transport, packet, 4), headerSize) != 0) {
            throw std::runtime_error("AIC ROM rejected block at bundle byte " + std::to_string(source + offset));
        }
    }
    for (const auto offset : {0u, (region.size / 8) * 4, region.size - 4}) {
        if (readWord(transport, region.address + offset) != u32(image, source + offset)) {
            throw std::runtime_error("RAM readback failed at bundle byte " + std::to_string(source + offset));
        }
    }
}
} // namespace

void upload(Transport& transport, const Bytes& image) {
    const auto groups = validateBundle(image);
    for (int i = 0; i < 3; ++i) {
        if (readWord(transport, chipRegister) != expectedChip)
            throw std::runtime_error("Unexpected or inconsistent AIC chip ID; no RAM written");
    }

    std::size_t source = tableSize;
    for (const auto& region : btRegions) {
        uploadRegion(transport, image, source, region);
        source += region.size;
    }
    for (std::size_t kind = 0; kind < groups.size(); ++kind) {
        for (const auto& word : groups[kind]) writeWord(transport, word);
        if (kind == 4) Sleep(1); // Round the upstream 500 us power-on delay up to 1 ms.
    }

    uploadRegion(transport, image, fmacOffset, fmac);
    for (const auto& field : fmacHeader) {
        if (readWord(transport, fmac.address + field.address) != field.value)
            throw std::runtime_error("FMAC header readback failed");
    }
    for (const auto& word : configuration) writeWord(transport, word);
    for (const auto& word : configuration) {
        if (readWord(transport, word.address) != word.value)
            throw std::runtime_error("FMAC configuration readback failed");
    }

    Bytes start = request(startCommand, 8, fmac.address);
    put32(start, headerSize + 4, 1); // HOST_START_APP_AUTO, no response expected
    transport.send(start);
}
} // namespace aic
