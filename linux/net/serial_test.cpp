// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the original modem code using only a private pseudoterminal.
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <termios.h>
#include <unistd.h>
#include <vector>
#include "always.h"
#include "wincomm.h"
#include "nullmgr.h"
#include "nulldlg.h"
#include "_timer.h"

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "%d: %s (last error %u, errno %d)\n", \
    __LINE__, #expr, unsigned(GetLastError()), errno); std::exit(1); } } while (false)

namespace {
HANDLE open_com()
{
    return CreateFileA("\\\\.\\COM1", GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                       FILE_FLAG_OVERLAPPED, nullptr);
}

void transfer(int master, unsigned char *bytes, size_t size, bool writing)
{
    while (size) {
        pollfd fd{master, short(writing ? POLLOUT : POLLIN), 0};
        CHECK(poll(&fd, 1, 1000) == 1);
        auto n = writing ? write(master, bytes, size) : read(master, bytes, size);
        CHECK(n > 0);
        bytes += n;
        size -= n;
    }
}

void overlapped(int master, int slave)
{
    HANDLE com = open_com();
    CHECK(com != INVALID_HANDLE_VALUE);
    CHECK(open_com() == INVALID_HANDLE_VALUE && GetLastError() == ERROR_SHARING_VIOLATION);
    DCB state{};
    CHECK(GetCommState(com, &state));
    state.BaudRate = 57600;
    state.ByteSize = 8;
    state.Parity = NOPARITY;
    state.StopBits = ONESTOPBIT;
    state.fInX = state.fOutX = FALSE;
    CHECK(SetCommState(com, &state));
    termios raw{};
    CHECK(!tcgetattr(slave, &raw) && cfgetospeed(&raw) == B57600);
    CHECK(!(raw.c_iflag & (IXON | IXOFF | ICRNL)) && !(raw.c_oflag & OPOST) &&
          !(raw.c_lflag & (ECHO | ICANON | ISIG)));
    DWORD lines;
    CHECK(!GetCommModemStatus(com, &lines) && GetLastError() == ERROR_NOT_SUPPORTED);
    CHECK(SetCommBreak(com) && ClearCommBreak(com));
    OVERLAPPED rx{}, tx{};
    rx.hEvent = CreateEventA(nullptr, TRUE, TRUE, nullptr);
    tx.hEvent = CreateEventA(nullptr, TRUE, TRUE, nullptr);
    CHECK(rx.hEvent && tx.hEvent);
    unsigned char data[] = {0x00, 0x03, 0x11, 0x13, 0x0d, 0x0a, 0x80, 0xff};
    unsigned char got[sizeof data]{};
    DWORD n;
    CHECK(!ReadFile(com, got, sizeof got, &n, &rx) && !n && GetLastError() == ERROR_IO_PENDING);
    CHECK(WaitForSingleObject(rx.hEvent, 0) == WAIT_TIMEOUT);
    CHECK(!GetOverlappedResult(com, &rx, &n, FALSE) && GetLastError() == ERROR_IO_INCOMPLETE);
    transfer(master, data, 3, true);
    transfer(master, data + 3, sizeof data - 3, true);
    CHECK(GetOverlappedResult(com, &rx, &n, TRUE) && n == sizeof data);
    CHECK(!std::memcmp(got, data, sizeof got));

    // The peer is not draining yet. More than a tty queue forces a pending write.
    std::vector<unsigned char> sent(65536), received(sent.size());
    for (size_t i = 0; i < sent.size(); ++i) sent[i] = i;
    CHECK(!WriteFile(com, sent.data(), sent.size(), &n, &tx) && GetLastError() == ERROR_IO_PENDING);
    std::fill(sent.begin(), sent.end(), 0);
    transfer(master, received.data(), received.size(), false);
    CHECK(WaitForSingleObject(tx.hEvent, 1000) == WAIT_OBJECT_0);
    CHECK(GetOverlappedResult(com, &tx, &n, FALSE) && n == received.size());
    for (size_t i = 0; i < received.size(); ++i) CHECK(received[i] == (i & 255));

    COMMTIMEOUTS timeout{};
    timeout.ReadTotalTimeoutConstant = 30;
    CHECK(SetCommTimeouts(com, &timeout));
    CHECK(!ReadFile(com, got, 1, &n, &rx) && GetLastError() == ERROR_IO_PENDING);
    CHECK(WaitForSingleObject(rx.hEvent, 1000) == WAIT_OBJECT_0);
    CHECK(GetOverlappedResult(com, &rx, &n, FALSE) && !n);
    timeout = {};
    CHECK(SetCommTimeouts(com, &timeout));
    CHECK(!ReadFile(com, got, 1, &n, &rx) && GetLastError() == ERROR_IO_PENDING);
    CHECK(PurgeComm(com, PURGE_RXABORT | PURGE_RXCLEAR));
    CHECK(!GetOverlappedResult(com, &rx, &n, FALSE) && GetLastError() == ERROR_OPERATION_ABORTED);
    CHECK(!ReadFile(com, got, 1, &n, &rx) && GetLastError() == ERROR_IO_PENDING);
    CHECK(!WriteFile(com, sent.data(), sent.size(), &n, &tx) && GetLastError() == ERROR_IO_PENDING);
    CHECK(CloseHandle(com));
    CHECK(WaitForSingleObject(tx.hEvent, 0) == WAIT_OBJECT_0);
    CHECK(tx.Internal == ERROR_OPERATION_ABORTED);
    CHECK(!tcflush(master, TCIFLUSH));
    CHECK(WaitForSingleObject(rx.hEvent, 0) == WAIT_OBJECT_0);
    CHECK(rx.Internal == ERROR_OPERATION_ABORTED);
    CHECK(!GetCommState(com, &state) && GetLastError() == ERROR_INVALID_HANDLE);
    CHECK(CloseHandle(rx.hEvent) && CloseHandle(tx.hEvent));
}

void modem(int master)
{
    WinModemClass port;
    char name[] = "COM1";
    CHECK(port.Serial_Port_Open(nullptr, 19200, 0, 8, 1) == INVALID_HANDLE_VALUE);
    CHECK(port.Serial_Port_Open(name, 12345, 0, 8, 1) == INVALID_HANDLE_VALUE);
    auto com = port.Serial_Port_Open(name, 19200, 0, 8, 1);
    CHECK(com != INVALID_HANDLE_VALUE);
    DCB state{};
    CHECK(port.Enter_Failsafe_Mode());
    CHECK(GetCommState(com, &state) && state.BaudRate == 9600 && !state.fOutxCtsFlow);
    port.Leave_Failsafe_Mode();
    CHECK(GetCommState(com, &state) && state.BaudRate == 19200 && state.fOutxCtsFlow);

    unsigned char data[] = {0x11, 0, 0xaa, 0x13, 0xff};
    unsigned char response[sizeof data]{};
    port.Write_To_Serial_Port(data, sizeof data);
    port.Wait_For_Serial_Write();
    transfer(master, response, sizeof response, false);
    CHECK(!std::memcmp(response, data, sizeof data));

    std::vector<unsigned char> stream(2 * SIZE_OF_WINDOWS_SERIAL_BUFFER + 19), out(stream.size());
    for (size_t i = 0; i < stream.size(); ++i) stream[i] = (i * 13) & 255;
    size_t sent = 0, used = 0;
    for (int spin = 0; spin < 4000 && used < out.size(); ++spin) {
        if (sent < stream.size()) {
            auto n = write(master, stream.data() + sent, stream.size() - sent);
            if (n > 0) sent += n;
            else CHECK(n < 0 && errno == EAGAIN);
        }
        int n = port.Read_From_Serial_Port(out.data() + used, std::min<size_t>(37, out.size() - used));
        CHECK(n >= 0 && n <= 37);
        if (!n) usleep(1000);
        used += n;
    }
    CHECK(sent == stream.size() && used == out.size() && stream == out);
    CHECK(!port.Read_From_Serial_Port(response, sizeof response));
    port.Serial_Port_Close();
    CHECK(port.Get_Port_Handle() == INVALID_HANDLE_VALUE);
    CHECK(port.Serial_Port_Open(name, 38400, 0, 8, 1) != INVALID_HANDLE_VALUE);
    CHECK(!port.Read_From_Serial_Port(response, sizeof response));
    port.Serial_Port_Close();
}

void game_packet(int master)
{
    constexpr int limit = 257;
    NullModemClass modem(8, 8, limit, 0x1234);
    CHECK(modem.Init(0x3f8, 4, nullptr, 38400, 0, 8, 1));
    CHECK(modem.Num_Connections() == 1);
    TickCount = 500;
    std::array<unsigned char, limit> data{}, got{};
    for (size_t i = 0; i < data.size(); ++i) data[i] = i * 7;
    CHECK(!modem.Send_Message(data.data(), limit + 1, 0));
    for (int size : {17, limit}) {
        CHECK(modem.Send_Message(data.data(), size, 0));
        CHECK(modem.Service());
        std::vector<unsigned char> packet(NullModemConnClass::Packet_Overhead_Size() + size + 1);
        transfer(master, packet.data(), packet.size(), false);
        CHECK(packet.back() == '\r');
        transfer(master, packet.data(), 5, true);
        CHECK(modem.Service());
        int received = 0;
        CHECK(!modem.Get_Message(got.data(), &received));
        transfer(master, packet.data() + 5, packet.size() - 5, true);
        for (int spin = 0; spin < 1000; ++spin) {
            CHECK(modem.Service());
            if (modem.Get_Message(got.data(), &received))
                break;
            usleep(1000);
        }
        CHECK(received == size && !std::memcmp(data.data(), got.data(), size));
    }
    modem.Shutdown();
    CHECK(!modem.Num_Connections() && !SerialPort);
}
// The entry points used by the original serial game dialog.
void session(int master)
{
    SerialSettingsType settings{};
    settings.Port = 0x3f8;
    settings.IRQ = 4;
    settings.Baud = 38400;
    Session.Type = GAME_NULL_MODEM;
    CHECK(NullModem.Detect_Port(&settings) == PORT_VALID);
    CHECK(Init_Null_Modem(&settings));
    TickCount = 500;
    // The original full-size progress/chat packet is larger than the
    // old 0xec-byte constant. It must pass through the game instance.
    unsigned char data[sizeof(SerialPacketType)] = {4, 3, 0, 1, 2};
    data[sizeof(data)-1] = 0x5a;
    CHECK(NullModem.Send_Private_Message(data, sizeof data, 1));
    CHECK(NullModem.Service());
    std::vector<unsigned char> wire(NullModemConnClass::Packet_Overhead_Size() + sizeof data + 1);
    transfer(master, wire.data(), wire.size(), false);
    transfer(master, wire.data(), wire.size(), true);
    unsigned char got[sizeof data]{};
    int size = 0, peer = -1;
    for (int spin = 0; spin < 1000; ++spin) {
        CHECK(NullModem.Service());
        if (NullModem.Get_Private_Message(got, &size, &peer))
            break;
        usleep(1000);
    }
    CHECK(peer == 0 && size == sizeof data && !std::memcmp(got, data, sizeof data));
    CHECK(NullModem.Num_Send() == 1);
    wire.resize(NullModemConnClass::Packet_Overhead_Size() + 1);
    transfer(master, wire.data(), wire.size(), false);
    transfer(master, wire.data(), wire.size(), true);
    for (int spin = 0; spin < 1000 && NullModem.Num_Send(); ++spin) {
        CHECK(NullModem.Service());
        usleep(1000);
    }
    CHECK(!NullModem.Num_Send());
    Shutdown_Modem();
    CHECK(!NullModem.Num_Connections() && !SerialPort);
}

void disconnect(int master)
{
    auto com = open_com();
    CHECK(com != INVALID_HANDLE_VALUE);
    OVERLAPPED op{};
    op.hEvent = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    unsigned char byte;
    DWORD n;
    CHECK(PurgeComm(com, PURGE_RXCLEAR));
    CHECK(!ReadFile(com, &byte, 1, &n, &op) && GetLastError() == ERROR_IO_PENDING);
    CHECK(!close(master));
    CHECK(WaitForSingleObject(op.hEvent, 1000) == WAIT_OBJECT_0);
    CHECK(!GetOverlappedResult(com, &op, &n, FALSE) && GetLastError() == ERROR_DEVICE_NOT_CONNECTED);
    CHECK(CloseHandle(com) && CloseHandle(op.hEvent));
}
} // namespace

int main()
{
    unsetenv("RA2_COM1");
    CHECK(open_com() == INVALID_HANDLE_VALUE && GetLastError() == ERROR_FILE_NOT_FOUND);
    CHECK(!setenv("RA2_COM1", "/dev/pts/../invalid", 1));
    CHECK(open_com() == INVALID_HANDLE_VALUE && GetLastError() == ERROR_ACCESS_DENIED);
    int master = posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    CHECK(master >= 0 && !grantpt(master) && !unlockpt(master));
#ifdef __APPLE__
    const char *path = ptsname(master);
    CHECK(path);
#else
    char path[128];
    CHECK(!ptsname_r(master, path, sizeof path));
#endif
    CHECK(!setenv("RA2_COM1", path, 1));
    int slave = open(path, O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    termios before{}, after{};
    CHECK(slave >= 0 && !tcgetattr(slave, &before));
    overlapped(master, slave);
    modem(master);
    game_packet(master);
    session(master);
    CHECK(!tcgetattr(slave, &after));
    CHECK(before.c_iflag == after.c_iflag && before.c_oflag == after.c_oflag &&
          before.c_cflag == after.c_cflag && before.c_lflag == after.c_lflag &&
          !std::memcmp(before.c_cc, after.c_cc, sizeof before.c_cc));
    CHECK(!close(slave));
    disconnect(master);
    return 0;
}
