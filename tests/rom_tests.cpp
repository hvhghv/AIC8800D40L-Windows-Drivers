#include "../src/rom.hpp"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
using aic::Bytes;
using Word = std::uint32_t;
constexpr Word romId = 0x40500000;
constexpr Word chip = 0x73c78820;
constexpr Word ram = 0x120000;
constexpr Word fmac = 42176;
constexpr Word packedSize = 384668;
constexpr std::uint16_t readOp = 0x400, writeOp = 0x402, blockOp = 0x40b, startOp = 0x40d;

void check(bool valid, const char* reason) {
    if (!valid) throw std::logic_error(reason);
}

// The mock runs on little-endian Windows x64, independently of the ROM encoder.
template<class T>
T at(const Bytes& bytes, std::size_t i) {
    check(i + sizeof(T) <= bytes.size(), "short packet or test fixture");
    T value;
    std::memcpy(&value, bytes.data() + i, sizeof(value));
    return value;
}

void append(Bytes& buffer, Word value) {
    const auto old = buffer.size();
    buffer.resize(old + sizeof(value));
    std::memcpy(buffer.data() + old, &value, sizeof(value));
}

Bytes loadFixture() {
    std::ifstream input("firmware.bin", std::ios::binary);
    Bytes image(packedSize);
    input.read(reinterpret_cast<char*>(image.data()), packedSize);
    check(input.good() && input.peek() == std::char_traits<char>::eof(), "missing or invalid firmware.bin");
    return image;
}

struct Step {
    std::uint16_t op;
    Word address;
    Word value; // Word for reads and writes, actual payload length for a block.
    Word source = 0;
};
using Trace = std::vector<Step>;

Trace expectedTrace(const Bytes& image) {
    Trace steps(3, Step{readOp, romId, chip});
    const auto region = [&](Word source, Word address, Word length, Word middle) {
        for (Word i = 0; i < length; i += 1024)
            steps.push_back({blockOp, address + i, (std::min)(1024u, length - i), source + i});
        for (Word i : {0u, middle, length - 4})
            steps.push_back({readOp, address + i, at<Word>(image, source + i)});
    };

    // File offsets and readbacks for the five-file USB U02 IPC distribution.
    region(1176, 0x201940, 1708, 852);
    region(2884, 0x1e0000, 28240, 14120);
    region(31124, 0x20b43c, 11052, 5524);

    // Use fixed offsets in the vendor table rather than the loader's parser.
    // PINF's two extension metadata pairs and VER_INFO must never become writes.
    constexpr Word usbMode[] = {1, 0xffffffff, 0, 5, 1, 1500000, 1, 0, 0x6f2f};
    struct Group { Word offset, pairs; };
    constexpr Group groups[] = {{40, 4}, {112, 27}, {352, 48}, {760, 9}, {856, 3}, {904, 23}};
    for (const auto& group : groups) {
        for (Word i = 0; i < group.pairs; ++i) {
            const Word offset = group.offset + i * 8;
            const Word value = group.offset == 760 && i < 9 ? usbMode[i] : at<Word>(image, offset + 4);
            steps.push_back({writeOp, at<Word>(image, offset), value});
        }
    }

    region(fmac, ram, 342492, 171244);
    steps.push_back({readOp, ram + 0x01c, 0x06090101});
    steps.push_back({readOp, ram + 0x198, 0x1735dc});
    steps.push_back({readOp, ram + 0x1a0, 0x176000});
    steps.push_back({readOp, ram + 0x1a4, 0x17ed7c});
    // USB U02 IPC header, patched addresses and block sizes from the pinned image.
    constexpr Word config[][2] = {
        {0x176000, 0x48435450}, {0x176008, 0x50544348}, {0x176004, 0x17ed7c}, {0x17600c, 3},
        {0x17ed7c, 0x173690}, {0x17ed80, 0xf3010000},
        {0x17ed84, 0x17374c}, {0x17ed88, 0x1000a},
        {0x17ed8c, 0x173764}, {0x17ed90, 1},
        {0x176030, 0}, {0x176034, 0}, {0x176038, 0}, {0x17603c, 0}
    };
    for (auto op : {writeOp, readOp})
        for (const auto& pair : config) steps.push_back({op, pair[0], pair[1]});
    steps.push_back({startOp, ram, 1});
    check(steps.size() == 33 + 376 + 114 + 14 + 1, "incorrect reference trace");
    return steps;
}

enum class Fault { none, wrongId, badTag, wrongReply, wrongAddress, shortHeader, truncated,
                   badLength, rejected, corruptReadback, lostUsb };

struct Mock final : aic::Transport {
    Mock(const Bytes& image, const Trace& trace, Fault fault = Fault::none, std::size_t failAt = 0)
        : image_(image), trace_(trace), fault_(fault), failAt_(failAt) {}

    const Bytes& image_;
    const Trace& trace_;
    Fault fault_;
    std::size_t failAt_;
    std::size_t sent = 0;
    bool booted = false;
    Bytes reply;

    void send(const Bytes& packet) override {
        check(reply.empty() && sent < trace_.size() && !booted, "commands out of order");
        const auto& step = trace_[sent++];
        check(at<std::uint16_t>(packet, 0) + 4u == packet.size(), "framing length");
        check(at<std::uint16_t>(packet, 2) == 0x11 && at<Word>(packet, 4) == 0,
              "framing type or dummy word");
        check(at<std::uint16_t>(packet, 10) == 1 && at<std::uint16_t>(packet, 12) == 100,
              "incorrect task IDs");
        check(at<std::uint16_t>(packet, 14) + 16u == packet.size(), "parameter length");
        check(at<std::uint16_t>(packet, 8) == step.op && at<Word>(packet, 16) == step.address,
              "unexpected opcode, address or transfer order");

        if (step.op == blockOp) {
            check(packet.size() == 1048 && at<Word>(packet, 20) == step.value, "block length");
            check(std::memcmp(packet.data() + 24, image_.data() + step.source, step.value) == 0,
                  "incorrect block contents");
            check(std::all_of(packet.begin() + 24 + step.value, packet.end(),
                              [](auto b) { return b == 0; }), "nonzero tail padding");
        } else if (step.op == readOp) {
            check(packet.size() == 20, "word read request size");
        } else {
            check(packet.size() == 24 && at<Word>(packet, 20) == step.value, "write or start value");
            if (step.op == startOp) {
                booted = true;
                return; // HOST_START_APP_AUTO has no confirmation.
            }
        }
        reply = {0, 0, 0x91, 0, static_cast<std::uint8_t>(step.op + 1), 4, 100, 0, 1, 0,
                 0, 0, 0, 0, 0, 0};
        if (step.op == blockOp) {
            reply[10] = 4;
            append(reply, 0);
        } else {
            reply[10] = 8;
            append(reply, step.address);
            append(reply, step.value);
        }
        reply[0] = static_cast<std::uint8_t>(reply.size() - 4);
    }

    Bytes receive() override {
        check(!reply.empty(), "unexpected receive");
        Bytes result;
        result.swap(reply);
        if (sent != failAt_ + 1) return result;
        switch (fault_) {
        case Fault::wrongId: result[22] = 0x07; break; // Non-H chip in the same family.
        case Fault::wrongAddress: result[16] ^= 1; break;
        case Fault::badTag: result[2] = 0x12; break;
        case Fault::wrongReply: result[4] ^= 1; break;
        case Fault::shortHeader: result.resize(5); break;
        case Fault::truncated: result.pop_back(); break;
        case Fault::badLength: result[10] = 0xff; break;
        case Fault::rejected: result[16] = 1; break;
        case Fault::corruptReadback: result[20] ^= 1; break;
        case Fault::lostUsb: throw std::runtime_error("disconnected");
        default: break;
        }
        return result;
    }
};

void expectFailure(const Bytes& image, const Trace& trace, Fault fault = Fault::none,
                   std::size_t failAt = 0) {
    Mock mock(image, trace, fault, failAt);
    try {
        aic::upload(mock, image);
    } catch (const std::runtime_error&) {
        check(!mock.booted && mock.sent == (fault == Fault::none ? 0 : failAt + 1),
              "invalid image reached USB or transfer continued past error");
        return;
    }
    throw std::logic_error("expected an error");
}

void tests() {
    Bytes image = loadFixture();
    const auto trace = expectedTrace(image);
    Mock success(image, trace);
    aic::upload(success, image);
    check(success.booted && success.sent == trace.size(), "incomplete boot sequence");

    for (auto fault : {Fault::badTag, Fault::wrongReply, Fault::wrongAddress, Fault::shortHeader,
                       Fault::truncated, Fault::badLength, Fault::wrongId})
        expectFailure(image, trace, fault);
    // A single-bit mismatch in either subsequent sample must prevent the first write.
    expectFailure(image, trace, Fault::corruptReadback, 1);
    expectFailure(image, trace, Fault::corruptReadback, 2);
    for (std::size_t i = 3; i < trace.size(); ++i) {
        const auto& step = trace[i];
        if (step.op == readOp)
            expectFailure(image, trace, Fault::corruptReadback, i);
        else if (step.op == blockOp && step.value < 1024)
            expectFailure(image, trace, Fault::rejected, i);
        else if (step.op == writeOp && (step.address == 0x201fc4 || step.address == 0x17603c))
            expectFailure(image, trace, Fault::wrongAddress, i);
    }
    expectFailure(image, trace, Fault::lostUsb, 10);

    // A changed table entry, an invalid FMAC pointer or a different USB PID must
    // be rejected before the first chip read, even with the correct total size.
    for (Word index : {0u, 32u, 40u, 760u, fmac + 0x1c, fmac + 0x198, fmac + 0x1a0,
                       fmac + 0x1a4, fmac + 85784 + 10}) {
        image[index] ^= 2;
        expectFailure(image, trace);
        image[index] ^= 2;
    }
    image.pop_back();
    expectFailure(image, trace);
}
} // namespace

int main() {
    try {
        tests();
        std::cout << "gtxaspec U02 IPC ROM tests passed (376 blocks, 128 writes, 33 reads, fault injection)\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "ROM test failed: " << e.what() << '\n';
        return 1;
    }
}
