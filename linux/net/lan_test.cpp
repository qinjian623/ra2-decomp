// SPDX-License-Identifier: GPL-3.0-or-later
// One instance of the original game LAN stack. The Python test starts two.
#include <SDL3/SDL.h>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "always.h"
#include "geometry.h"
#include "rect.h"
#include "globals.h"
#include "ipxmgr.h"
#include "wspipx.h"
#include "_keyboar.h"
#include "keyboard.h"
#include "session.h"
#include "closing_message.h"
#include "queue.h"
#include "window.h"

extern bool Init_Network();
extern void Shutdown_Network();
extern bool Process_Global_Packet(GlobalPacketType *, IPXAddressClass *);
extern int __fastcall Extract_Compressed_Events(void *, int);
extern LRESULT CALLBACK Windows_Procedure(HWND, UINT, UINT, LONG);

namespace {
const char *role;
#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "%s:%d: %s (WSA error %d)\n", role, __LINE__, #expr, WSAGetLastError()); \
    std::exit(1); } } while (false)

// Lose selected sends before UDP delivery. Only this two-process test
// uses the subclass, so the real IPX queues still handle retransmission.
struct TestIPX final : IPXInterfaceClass {
    int drop = 0;
    SOCKET id() const { return Socket; }

    void WriteTo(void *data, int size, void *address, int length,
                 bool alternate, bool flag, unsigned short port) override
    {
        if (drop) {
            --drop;
            return;
        }
        IPXInterfaceClass::WriteTo(data, size, address, length, alternate, flag, port);
    }
};

LRESULT CALLBACK procedure(HWND window, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_IPXASYNCEVENT) return Windows_Procedure(window, msg, wp, lp);
    return DefWindowProcA(window, msg, wp, lp);
}

template<class F>
void wait_for(const char *stage, F done)
{
    const auto end = SDL_GetTicks() + 4000;
    do {
        CHECK(Ipx.Service());
        if (done()) return;
        SDL_Delay(2);
    } while (SDL_GetTicks() < end);
    std::fprintf(stderr, "%s: timeout waiting for %s (global %d/%d, private %d/%d)\n",
                 role, stage, Ipx.Global_Num_Send(), Ipx.Global_Num_Receive(),
                 Ipx.Private_Num_Send(), Ipx.Private_Num_Receive());
    std::exit(1);
}

GlobalPacketType receive_global(NetCommandType expected, IPXAddressClass &sender)
{
    GlobalPacketType packet{};
    int length = 0;
    unsigned short product = 0;
    wait_for("lobby message", [&] { return Ipx.Get_Global_Message(&packet, &length, &sender, &product); });
    CHECK(length == sizeof(packet) && product == IPXGlobalConnClass::COMMAND_AND_CONQUER4);
    CHECK(!sender.Is_Broadcast() && packet.Command == expected);
    return packet;
}

// FRAMEINFO carries the frame and player shared by the following compressed
// events. Use the same layout as Build_Send_Packet in queue.cpp.
void send_frame(int player, int peer)
{
    EventClass header(player, EventClass::FRAMEINFO);
    header.IsExecuted = false;
    header.Frame = 42;
    header.Data.FrameInfo = {};
    header.Data.FrameInfo.CommandCount = 1;
    header.Data.FrameInfo.Delay = 3;
    EventClass speed(player, EventClass::GAMESPEED, 3 + player);
    constexpr size_t head = offsetof(EventClass, Data) + sizeof(header.Data.FrameInfo);
    unsigned char packet[head + 1 + sizeof(speed.Data.General)]{};
    std::memcpy(packet, &header, head);
    packet[head] = speed.Type;
    std::memcpy(packet + head + 1, &speed.Data.General, sizeof(speed.Data.General));
    CHECK(Ipx.Send_Private_Message(packet, sizeof(packet), 1, peer));
}

void receive_frame(int peer)
{
    unsigned char packet[WS_RECEIVE_BUFFER_LEN]{};
    int length = 0, sender = -1;
    wait_for("private frame", [&] { return Ipx.Get_Private_Message(packet, &length, &sender); });
    CHECK(sender == peer && length == 19 && packet[0] == EventClass::FRAMEINFO && packet[14] == EventClass::GAMESPEED);
    CHECK(!DoList.Count && Extract_Compressed_Events(packet, length) == 2 && DoList.Count == 2);
    auto &frame = DoList[0];
    auto &speed = DoList[1];
    CHECK(frame.Type == EventClass::FRAMEINFO && frame.ID == peer && frame.Frame == 42);
    CHECK(frame.Data.FrameInfo.CommandCount == 1 && frame.Data.FrameInfo.Delay == 3);
    CHECK(speed.Type == EventClass::GAMESPEED && speed.ID == peer && speed.Frame == 42);
    CHECK(speed.Data.General.Value == 3 + peer);
    DoList.Init();
}

void exchange(bool host, TestIPX &ipx, bool loss)
{
    IPXAddressClass peer;
    int other = host ? 1 : 0;
    wchar_t name[] = L"Peer";
    if (host) {
        std::strcpy(Session.Handle, "Host");
        std::memcpy(Session.GameName, L"Host", sizeof(L"Host"));
        Session.NetOpen = true;
        Session.NetStealth = false;
        std::puts("ready");
        std::fflush(stdout);
        auto query = receive_global(NET_QUERY_GAME, peer);
        CHECK(!std::strcmp(query.Name, "Guest"));
        CHECK(Process_Global_Packet(&query, &peer));
    } else {
        GlobalPacketType question{};
        question.Command = NET_QUERY_GAME;
        std::strcpy(question.Name, "Guest");
        CHECK(Ipx.Send_Global_Message(&question, sizeof(question)));
        auto reply = receive_global(NET_ANSWER_GAME, peer);
        CHECK(!std::strcmp(reply.Name, "Host") && reply.GameInfo.IsOpen);
    }
    CHECK(Ipx.Create_Connection(other, name, &peer));
    CHECK(Ipx.Num_Connections() == 1 && Ipx.Connection_ID(0) == other);
    if (host) {
        receive_frame(other);
        if (loss) ipx.drop = 1;
        send_frame(0, other);
    } else {
        send_frame(1, other);
        receive_frame(other);
    }
    wait_for("acknowledgements", [] { return !Ipx.Private_Num_Send() && !Ipx.Global_Num_Send(); });
    CHECK(Ipx.Delete_Connection(other) && Ipx.Num_Connections() == 0);
    CHECK(!ipx.drop);

    if (loss && host) {
        GlobalPacketType reject{};
        reject.Command = NET_REJECT_JOIN;
        reject.Reject.Why = 3;
        ipx.drop = 2;
        ra2::net::send_closing_message(reject, peer);
        CHECK(!ipx.drop && !Ipx.Global_Num_Send());
    } else if (loss) {
        CHECK(receive_global(NET_REJECT_JOIN, peer).Reject.Why == 3);
    }
}
} // namespace

int main(int argc, char **argv)
{
    role = argc > 1 ? argv[1] : "test";
    const bool host = !std::strcmp(role, "host");
    CHECK(argc == 4 && (host || !std::strcmp(role, "guest")));
    const int port = std::atoi(argv[2]);
    CHECK(port >= 1024 && port <= 65535);
    // Never inherit the user's LAN peers into this test.
    unsetenv("RA2_IPX_LOCAL");
    unsetenv("RA2_IPX_PEERS");
    if (!std::strcmp(argv[3], "direct")) {
        setenv("RA2_IPX_LOCAL", host ? "127.0.0.2" : "127.0.0.3", 1);
        setenv("RA2_IPX_PEERS", host ? "127.0.0.3" : "127.0.0.2", 1);
    }
    WNDCLASSA wc{};
    wc.lpfnWndProc = procedure;
    wc.lpszClassName = "ra2-lan-test";
    wc.hInstance = GetModuleHandleA(nullptr);
    CHECK(RegisterClassA(&wc));
    MainWindow = CreateWindowExA(0, wc.lpszClassName, role, 0, 0, 0, 320, 200,
                                 nullptr, nullptr, wc.hInstance, nullptr);
    CHECK(MainWindow);
    KeyboardClass keyboard;
    Keyboard = &keyboard;
    Session.Type = GAME_IPX;
    CHECK(!PacketTransport && Ipx.Is_IPX());
    auto *ipx = new TestIPX;
    PacketTransport = ipx;
    Ipx.Set_Socket(htons(static_cast<unsigned short>(port)));
    CHECK(Init_Network());
    if (host) {
        const auto old = ipx->id();
        Shutdown_Network();
        PacketTransport = ipx = new TestIPX;
        Ipx.Set_Socket(htons(static_cast<unsigned short>(port)));
        CHECK(Init_Network() && old && old != ipx->id());
        // A delayed read from the old socket should leave the new queue
        // alone. A read for the actual, empty socket returns WSAEWOULDBLOCK.
        WSASetLastError(0);
        CHECK(!ipx->Message_Handler(MainWindow, WM_IPXASYNCEVENT, old, FD_READ));
        CHECK(!WSAGetLastError());
        CHECK(!ipx->Message_Handler(MainWindow, WM_IPXASYNCEVENT, ipx->id(), FD_READ));
        CHECK(WSAGetLastError() == WSAEWOULDBLOCK);
    }
    exchange(host, *ipx, !std::strcmp(argv[3], "direct"));
    Shutdown_Network();
    CHECK(!PacketTransport);
    Keyboard = nullptr;
    DestroyWindow(MainWindow);
    MainWindow = nullptr;
    ra2::window::shutdown();
}
