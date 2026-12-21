// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <SDL3/SDL.h>
#include "globals.h"
#include "ipxmgr.h"
#include "msgloop.h"
#include "session.h"

namespace ra2::net {
// After rejecting a join or leaving a match, the next step is to close
// the socket. Give the original IPX queue a chance to resend if the first
// message was lost, but bound the wait if the other player has gone.
inline void send_closing_message(GlobalPacketType& packet, IPXAddressClass& peer)
{
    Ipx.Save_Timing();
    Ipx.Set_External_Timing(TIMER_SECOND / 10, unsigned(-1), TIMER_SECOND);
    if (Ipx.Send_Global_Message(&packet, sizeof(packet), 1, &peer)) {
        const Uint64 until = SDL_GetTicks() + 500;
        while (Ipx.Service() && Ipx.Global_Num_Send() && MainWindow && SDL_GetTicks() < until) {
            Windows_Message_Handler();
            SDL_Delay(4);
        }
    }
    Ipx.Restore_Timing();
}
} // namespace ra2::net
