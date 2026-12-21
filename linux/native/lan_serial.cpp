// SPDX-License-Identifier: GPL-3.0-or-later
// A direct two-player game uses the original serial queue for the lobby,
// loading progress, chat and synchronized commands. No IPX adapter is opened.
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstring>
#include "always.h"
#include "globals.h"
#include "wincomm.h"
#include "nullmgr.h"
#include "nulldlg.h"
#include "_timer.h"
#include "msgloop.h"
#include "lan_lobby.h"
#include "lan_names.h"
#include "connection_port.h"

namespace ra2::game {
bool serial_lobby(LanLobby& ui, unsigned port, bool host, unsigned map, unsigned rules,
                  unsigned long long deadline, bool (*cancel)())
{
    if (!serial_port(port) || ui.seats.total() != 2) return false;
    constexpr int addresses[] = {0x3f8, 0x2f8, 0x3e8, 0x2e8};
    SerialSettingsType settings{};
    settings.Port = addresses[port - 1];
    settings.IRQ = (port & 1) ? 4 : 3;
    settings.Baud = 38400;
    Session.ModemType = host ? MODEM_NULL_HOST : MODEM_NULL_JOIN;
    Session.SerialDefaults = settings;
    if (!Init_Null_Modem(&settings)) {
        ui.notice = LanNotice::serial;
        std::fprintf(stderr, "ra2: cannot open COM%u, check RA2_COM%u\n", port, port);
        return false;
    }
    NullModem.Set_Timing(TIMER_SECOND / 4, (unsigned)-1, 65 * TIMER_SECOND);
    constexpr int version = 0x53455202;
    SerialPacketType sent{};
    sent.Command = SERIAL_GAME_OPTIONS;
    sent.ID = Session.ModemType;
    std::strcpy(sent.Name, Session.Handle);
    sent.ScenarioInfo.BuildNumber = version;
    sent.ScenarioInfo.MinVersion = map;
    sent.ScenarioInfo.MaxVersion = rules;
    // Older cable peers compare Credits verbatim. Keep that word unchanged
    // and use the original scenario fields only to explain a rejected game.
    sent.ScenarioInfo.Credits = ui.options(false);
    if (ui.base_battle()) {
        sent.ScenarioInfo.IsBases = true;
        sent.ScenarioInfo.UnitCount = Session.Options.UnitCount;
        sent.ScenarioInfo.IsBuildOffAlly = Session.Options.BuildOffAlly;
    }
    sent.ScenarioInfo.FileLength = ui.starts();
    put_lan_name(sent, ui.display_names[ui.seats.local]);
    if (!NullModem.Send_Message(&sent, sizeof(sent), 1)) return false;

    // Let the serial connection resend the same offer while waiting for
    // the other player. Leave the peer's loading reports in its queue.
    bool received = false;
    while (!cancel()) {
        auto now = SDL_GetTicks();
        if (!ui.tick(now < deadline ? unsigned(deadline - now) : 0)) return false;
        Windows_Message_Handler();
        if (cancel() || !NullModem.Service()) break;
        int size = 0;
        if (!received && NullModem.Get_Message(NullModem.BuildBuf, &size)) {
            SerialPacketType peer{};
            if (size != sizeof(peer)) continue;
            std::memcpy(&peer, NullModem.BuildBuf, sizeof(peer));
            if (std::memcmp(&peer.Command, &sent.Command, sizeof(sent.Command)) ||
                peer.ScenarioInfo.BuildNumber != version) continue;
            received = true;
            const auto& info = peer.ScenarioInfo;
            if (peer.ID != (host ? MODEM_NULL_JOIN : MODEM_NULL_HOST)) ui.notice = LanNotice::role;
            else if (info.MinVersion != map || info.MaxVersion != rules ||
                     info.Credits != sent.ScenarioInfo.Credits || info.FileLength != unsigned(ui.starts())) {
                const unsigned army = info.IsBases ? LanLobby::army_flags(info.UnitCount, info.IsBuildOffAlly) : 0;
                ui.notice = ui.mismatch(info.Credits | army, info.FileLength, info.MinVersion != map);
            } else {
                ui.display_names[host ? 1 : 0] = read_lan_name(peer);
            }
        }
        if (received && !NullModem.Num_Send()) {
            if (ui.notice != LanNotice::none) return false;
            NullModem.Set_Timing(TIMER_SECOND / 4, (unsigned)-1, 10 * TIMER_SECOND);
            std::printf("ra2: COM%u direct cable at %d baud, %s\n", port, settings.Baud, Session.Handle);
            std::fflush(stdout);
            return true;
        }
        SDL_Delay(4);
    }
    if (ui.notice == LanNotice::none && !ui.cancelled()) ui.notice = LanNotice::missing;
    return false;
}
} // namespace ra2::game
