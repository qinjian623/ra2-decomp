// SPDX-License-Identifier: GPL-3.0-or-later
#include "trial_results.h"
#include "engine_skirmish.h"
#include "team_labels.h"
#include "lan_mission_test.h"
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "dsurface.h"
#include "_rect.h"
#include "_rand.h"
#include "scenario.h"
#include "house.h"
#include "session.h"
#include "stimer.h"
#include <cstdio>
#include <cstring>

void MP_Tally_Scores();

namespace ra2::trial {
using namespace pixels;
namespace {
constexpr int panel_width = 738, row_height = 43, button_width = 212, button_height = 44;
constexpr Color colors[] = {rgb(0xff9480), rgb(0x7bbcff), rgb(0x6fd68b), rgb(0xf2d476),
                            rgb(0xffae61), rgb(0xff9dc9), rgb(0x55def2), rgb(0xc995fc)};
constexpr Results::Button buttons[] = {Results::Button::field, Results::Button::restart, Results::Button::leave};
constexpr int button_x(int column) { return 27 + 236 * column; }
}

bool Results::collect(int humans, bool restart, bool test,
                      const std::array<std::string, 8>* names)
{
    static_assert(MAX_MULTI_NAMES == std::size(colors));
    if (!Scen || !PlayerPtr || Session.MaxPlayers < 2 || Session.MaxPlayers > MAX_MULTI_NAMES ||
        Houses.Count() < Session.MaxPlayers) return false;
    // Winners receive a random bonus. Tally exactly once, after the last
    // recorded frame. Looking at the table must not advance the game RNG.
    auto saved = Scen->RandomNumber;
    MP_Tally_Scores();
    Scen->RandomNumber = saved;
    if (Session.NumScores != Session.MaxPlayers) {
        std::fprintf(stderr, "ra2: score table has %d of %d players\n", Session.NumScores, Session.MaxPlayers);
        return false;
    }
    rows = Session.NumScores;
    const unsigned teams = game::team_code();
    for (int i = 0; i < rows; ++i) {
        const auto& score = Session.Score[i];
        auto* owner = Houses[i];
        if (!owner || owner->Scheme != score.Scheme) return false;
        const int color = i < 2 && Session.Type == GAME_SKIRMISH && Session.PrefColor == 1 ? 1 - i : i;
        const Color paint = configured_battle() ? Color(DSurface::Build_Hicolor_Pixel(owner->RemapColorRGB)) : colors[color];
        players[i] = {game::team_at(teams, i) + 1, score.Built[0], score.Kills[0], score.Lost[0],
                      score.Score[0], int(owner->Available_Money()), owner == PlayerPtr,
                      i >= humans, score.Wins != 0, paint,
                      names && i < humans ? (*names)[i] : std::string{}};
        const auto& p = players[i];
        if (test) std::printf("result %d %d %d %d %d %d %d %d %d\n", i + 1, p.team, int(p.ai),
                              int(p.won), p.built, p.kills, p.lost, p.score, p.credits);
    }
    seconds = Frame / TICKS_PER_SECOND;
    height = 200 + rows * row_height;
    left = (VisibleRect.Width - panel_width) / 2;
    top = (VisibleRect.Height - height) / 2;
    screen.resize(VisibleRect.Width * VisibleRect.Height);
    can_restart = restart;
    visible = true;
    return true;
}

Results::Button Results::point(int x, int y) const
{
    x -= left;
    y -= top + height - 67;
    if (y >= 0 && y < button_height) {
        for (int i = 0; i < 3; ++i) {
            if (x >= button_x(i) && x < button_x(i) + button_width &&
                (buttons[i] != Button::restart || can_restart)) return buttons[i];
        }
    }
    return Button::none;
}

Color* Results::draw(const char* outcome)
{
    const int w = VisibleRect.Width, h = VisibleRect.Height;
    Canvas c{screen.data(), w, w, h};
    c.box(0, 0, w, h, rgb(0x09141c));
    const bool draw = std::strcmp(outcome, "DRAW") == 0;
    const Color accent = draw ? amber :
                         !std::strcmp(outcome, "TRIAL WON") ? cyan : colors[0];
    c.box(left, top, panel_width, height, border);
    c.box(left + 1, top + 1, panel_width - 2, height - 2, dark);
    c.box(left, top, panel_width, 3, accent);
    c.label(left + 28, top + 28, outcome, accent, 3);
    if (!draw) {
        c.diamond(left + 285, top + 37, 5, amber);
        c.label(left + 304, top + 33, "WINNER", amber, 1);
    }
    c.label(left + 470, top + 33, "GAME TIME", muted, 1);
    char time[32];
    std::snprintf(time, sizeof(time), "%02d:%02d:%02d", seconds / 3600, (seconds / 60) % 60, seconds % 60);
    c.label(left + 610, top + 30, time, paper);
    c.box(left + 27, top + 68, 684, 1, border);
    constexpr const char* headings[] = {"PLAYER", "TEAM", "BUILT", "KILLS", "LOST", "CREDITS", "SCORE"};
    constexpr int columns[] = {39, 182, 247, 330, 414, 494, 620};
    for (int i = 0; i < 7; ++i) c.label(left + columns[i], top + 86, headings[i], muted);
    for (int i = 0; i < rows; ++i) {
        const auto& p = players[i];
        const int y = top + 115 + i * row_height;
        c.box(left + 27, y, 684, row_height - 3,
              p.local ? rgb(0x1d3b41) : i % 2 ? rgb(0x12232f) : rgb(0x162c36));
        c.box(left + 27, y, 5, row_height - 3, p.color);
        auto value = [&](int x, int n, Color ink) {
            char buf[16];
            std::snprintf(buf, sizeof(buf), "%d", n);
            c.label(left + x, y + 13, buf, ink, std::strlen(buf) > 7 ? 1 : 2);
        };
        value(42, i + 1, p.color);
        const char* role = p.local ? "YOU" : p.ai ? "AI" : "PLAYER";
        if (p.name.empty()) {
            c.label(left + 63, y + 13, role, p.color);
        } else {
            // Keep the name literal in either language. Leave the lower line for the role and winner.
            if (!i18n::draw_name(c, left + 63, y + 3, 120, p.name, p.color)) {
                std::string text;
                for (unsigned char ch : p.name) {
                    if ((ch & 0xc0) == 0x80) continue;
                    text += ch < 128 ? char(ch) : '?';
                    if (text.size() == 20) break;
                }
                const int scale = text.size() > 10 ? 1 : 2;
                c.literal(left + 63, y + (scale == 1 ? 6 : 3), text, p.color, scale);
            }
            c.label(left + 63, y + 25, role, muted, 1);
        }
        if (p.won && !draw) c.diamond(left + 153, y + (p.name.empty() ? 19 : 28), 5, amber);
        c.label(left + 197, y + 13, game::team_label(p.team).number, p.team ? paper : muted);
        value(columns[2], p.built, paper);
        value(columns[3], p.kills, paper);
        value(columns[4], p.lost, paper);
        value(columns[5], p.credits, paper);
        value(columns[6], p.score, p.won && !draw ? amber : paper);
    }
    constexpr const char* labels[] = {"F2  FIELD", "R  RESTART", "ESC  LEAVE"};
    const int y = top + height - 67;
    for (int i = 0; i < 3; ++i) {
        if (buttons[i] == Button::restart && !can_restart) continue;
        const int x = left + button_x(i);
        const auto ink = pressed == buttons[i] ? cyan : border;
        c.box(x, y, button_width, button_height, ink);
        c.box(x + 1, y + 1, button_width - 2, button_height - 2, rgb(0x18313d));
        const int length = i18n::chinese() ? i18n::measure(i18n::translate(labels[i]), 16)
                                             : int(std::strlen(labels[i])) * 12;
        c.label(x + (button_width - length) / 2, y + 15, labels[i], paper);
    }
    return screen.data();
}
} // namespace ra2::trial
