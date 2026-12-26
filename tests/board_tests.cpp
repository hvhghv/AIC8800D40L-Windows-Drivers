#include "../src/board.hpp"
#include <iostream>

namespace {
using aic::Info;

void check(bool ok, const char* reason) {
    if (!ok) throw std::logic_error(reason);
}

void mustReject(const Info* list, ULONG count) {
    try {
        (void)aic::selectBootDevice(list, count);
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::logic_error("unexpected device accepted");
}

void tests() {
    Info board{{L"USB\\VID_A69C&PID_8D80", L"20220103"}, 2, 4, 3,
               {18, 1, 0, 2, 0, 0, 0, 64, 0x9c, 0xa6, 0x80, 0x8d, 0, 1, 1, 2, 3, 1}};
    auto other = board;
    wcscpy_s(other.id.device, L"USB\\VID_368B&PID_8D81");
    mustReject(nullptr, 0);
    mustReject(&other, 1);
    for (auto port : {1u, 2u, 4u, 7u, 16u, 32u}) {
        board.port = port;
        ++board.filter;
        const Info list[] = {other, board};
        const auto id = aic::selectBootDevice(list, 2);
        check(!wcscmp(id.device, board.id.device) && !wcscmp(id.instance, board.id.instance),
              "incorrect adapter chosen");
    }
    auto wrong = board;
    wcscpy_s(wrong.id.instance, L"202201030");
    mustReject(&wrong, 1);
    const Info ambiguous[] = {board, wrong};
    mustReject(ambiguous, 2);
    wrong = board;
    wrong.port = 1;
    const Info twins[] = {board, wrong};
    mustReject(twins, 2);
    wrong.speed = 2;
    mustReject(&wrong, 1);
    wrong = board;
    wrong.descriptor[12] ^= 1;
    mustReject(&wrong, 1);
    wrong = board;
    wcscpy_s(wrong.id.device, L"USB\\VID_A69C&PID_8D81");
    mustReject(&wrong, 1);
    wcscpy_s(wrong.id.device, L"USB\\VID_A69C&PID_8D80&MI_00");
    mustReject(&wrong, 1);

    using aic::retryBlocked;
    const auto old = L"USBROOT(0)#USB(7)#USB(4)";
    check(retryBlocked(10, 69, old, old), "same port must wait");
    check(retryBlocked(10, 11, old, L""), "missing location must retain guard");
    check(!retryBlocked(10, 11, old, L"USBROOT(0)#USB(7)#USB(1)"), "new port blocked");
    check(!retryBlocked(10, 11, old, L"USBROOT(0)#USB(1)#USB(4)"), "new hub blocked");
    check(!retryBlocked(10, 70, old, old), "guard did not expire");
    check(!retryBlocked(0, 11, old, old), "guard not cleared after success");
}
} // namespace

int main() {
    try {
        tests();
        std::cout << "USB selection tests passed (port changes, identity, duplicates, retry guard)\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "USB selection test failed: " << e.what() << '\n';
        return 1;
    }
}
