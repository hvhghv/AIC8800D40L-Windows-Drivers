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

    // A runtime sibling neither participates in boot selection nor establishes
    // success on the target port, even when both devices report the same serial.
    auto sibling = board;
    wcscpy_s(sibling.id.device, L"USB\\VID_A69C&PID_8D81");
    const Info dual[] = {sibling, board};
    const auto selected = aic::selectBootDevice(dual, 2);
    check(!wcscmp(selected.device, board.id.device), "runtime sibling blocked selection");
    using aic::runtimeParentId;
    check(runtimeParentId(L"USB\\VID_A69C&PID_8D81\\20220103"), "serial parent missing");
    check(runtimeParentId(L"usb\\vid_a69c&pid_8d81\\6&ABC&0&2"), "hub suffix not accepted");
    check(!runtimeParentId(L"USB\\VID_A69C&PID_8D81&MI_02\\6&ABC"), "child treated as parent");
    check(!runtimeParentId(L"USB\\VID_A69C&PID_8D81\\"), "empty instance accepted");
    check(!runtimeParentId(L"USB\\VID_A69C&PID_8D80\\20220103"), "boot treated as runtime");

    using aic::retryBlocked;
    const auto old = L"USBROOT(0)#USB(7)#USB(4)";
    check(aic::samePort(old, old), "same port not accepted");
    check(!aic::samePort(L"", L""), "unknown location counted as a match");
    check(!aic::samePort(old, L"USBROOT(0)#USB(10)"), "other card accepted");
    check(!aic::samePort(old, L"USBROOT(0)#USB(7)#USB(40)"), "port prefix accepted");
    using aic::Kind;
    check(runtimeParentId(L"USB\\VID_368B&PID_8D81\\20220103"), "missing branded WLAN");
    check(!runtimeParentId(L"USB\\VID_368B&PID_8D81&MI_02\\20220103"), "unexpected child");
    check(aic::parentKind(L"USB\\VID_A69C&PID_8D80\\6&ABC&0&2")==Kind::Boot,
          "boot instance must remain visible even with a generated suffix");
    check(aic::uploadedDevice(Kind::Aic, old, old), "target not accepted");
    check(!aic::uploadedDevice(Kind::Branded, old, old), "wrong firmware counted");
    check(!aic::uploadedDevice(Kind::Aic, old, L"USBROOT(0)#USB(1)"), "other WLAN counted");
    constexpr ULONGLONG peer = 0x02123456789aULL;
    check(aic::peerAllowed(peer,1,Kind::Aic,peer), "missing registered AIC peer");
    check(aic::peerAllowed(peer,1,Kind::Branded,peer), "missing registered branded peer");
    check(!aic::peerAllowed(peer,1,Kind::Aic,peer+1), "reverse insertion not blocked");
    check(!aic::peerAllowed(peer,0,Kind::Other,0), "absent commercial peer");
    check(!aic::peerAllowed(peer,2,Kind::Aic,peer), "too many peers");
    check(!aic::peerAllowed(0,1,Kind::Aic,0), "ambiguous unregistered AIC peer");
    check(aic::peerAllowed(0,0,Kind::Other,0), "single-card mode broken");
    check(aic::peerAllowed(0,1,Kind::Branded,0), "branded adapter blocked single mode");
    check(!aic::validMac(0) && !aic::validMac(0xffffffffffffULL) &&
          !aic::validMac(0x010000000001ULL), "invalid permanent MAC accepted");
    check(aic::distinctPair(peer,peer,peer+1), "valid pair rejected");
    check(!aic::distinctPair(peer,peer,peer) && !aic::distinctPair(peer,peer+1,peer+2) &&
          !aic::distinctPair(peer,0,peer+1), "lost or duplicate peer counted");
    aic::BootWindow gate;
    check(!gate.ready(0,1,1,old) && !gate.ready(5999,1,1,old), "native grace too short");
    check(gate.ready(6000,1,1,old), "stable boot not accepted");
    check(!gate.ready(6001,2,1,old) && !gate.ready(12001,1,1,old), "ambiguous boot retained");
    check(!gate.ready(18001,1,2,old), "new device reused old deadline");
    check(!gate.ready(24001,1,2,L"USBROOT(0)#USB(1)"), "new path reused old deadline");
    check(!gate.ready(30001,1,2,L"") && !gate.ready(36001,1,0,old), "bad identity accepted");
    check(!gate.ready(42001,1,1,old) && gate.ready(48001,1,1,old), "rescan did not recover");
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
        std::cout << "USB selection tests passed (dual NIC, port matching, identity, duplicates, retry guard)\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "USB selection test failed: " << e.what() << '\n';
        return 1;
    }
}
