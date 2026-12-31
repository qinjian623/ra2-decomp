// SPDX-License-Identifier: GPL-3.0-or-later
// Run the generated mission with the normal tactical input and game loop.
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>
#include "pixels.h"
#include "panel_shortcuts.h"
#include "minimap.h"
#include "lan_chat.h"
#include "lan_diplomacy.h"
#include "lan_lobby.h"
#include "lan_speed.h"
#include "lan_save.h"
#include "../font/menu_text.h"
#include "../font/localization.h"
#include "always.h"
#include "globals.h"
#include "aircraft.h"
#include "infantry.h"
#include "animtype.h"
#include "geometry.h"
#include "ilocos.h"
#include "_map.h"
#include "_rect.h"
#include "_tactica.h"
#include "_rand.h"
#include "_rules.h"
#include "rules.h"
#include "cell.h"
#include "conquer.h"
#include "goptions.h"
#include "_tooltip.h"
#include "cctooltip.h"
#include "event.h"
#include "queue.h"
#include "house.h"
#include "input_events.h"
#include "keyboard.h"
#include "mainloop.h"
#include "mission_test.h"
#include "settings.h"
#include "trial_music.h"
#include "trial_slots.h"
#include "trial_record.h"
#include "trial_results.h"
#include "trial_campaign.h"
#include "factory_session.h"
#include "factory_panel.h"
#include "trial_flight.h"
#include "trial_naval.h"
#include "trial_engineer.h"
#include "trial_sidebar.h"
#include "trial_shields.h"
#include "base_mission_test.h"
#include "engine_skirmish.h"
#include "base_controls_test.h"
#include "base_lan_test.h"
#include "lan_mission_test.h"
#include "mouse.h"
#include "_xmouse.h"
#include "wwmous.h"
#include "_convert.h"
#include "bsurface.h"
#include "_surface.h"
#include "movie.h"
#include "mission_video.h"
#include "mission_video_test.h"
#include "draw.h"
#include "msgloop.h"
#include "saveload.h"
#include "scenario.h"
#include "session.h"
#include "tactical.h"
#include "unit.h"
#include "windlg.h"
#include "window.h"
#include "linux_capture.h"

extern bool (*Message_Intercept_Handler)(MSG&);
extern Rect BriefingButtonRect, OptionsButtonRect;
extern bool TrialSkirmishTest;
void __cdecl Process_Mouse_Unthreaded();
namespace OwnerDraw { extern bool UseTemplateControls; }

namespace {
using namespace ra2::pixels;
// The original radar gadget and Ingame_Menu_Dialog use value 9 for Restate_Mission.
constexpr auto briefing_dialog = static_cast<SpecialDialogType>(9);
constexpr char quick[] = "trial.quick";
constexpr char disk[] = "trial.disk";
constexpr int width = 168;
using ra2::trial::SlotMode;
enum class Action { none, advance, skip_movie, pause, step, save, load, save_disk, load_disk, save_named, load_named, delete_named, restart, quit };

// The engine always works under the generated mission directory. Only
// trial_store.py reads or replaces the per-user, per-map archive.
const char* disk_error(bool writing, const ra2::trial::SlotChoice* slot = nullptr)
{
    const char* operation = !writing ? "read" : slot && !slot->overwrite ? "create" : "write";
    const int code = ra2::trial::store_command(operation, slot ? slot->key() : nullptr);
    if (!writing && code == 2) return "NO DISK SAVE";
    if (code == 3) return "INCOMPATIBLE SAVE";
    if (code) return "DISK UNAVAILABLE";
    if (!writing && !Can_Load_Game(disk, Session.Type)) return "INCOMPATIBLE SAVE";
    return nullptr;
}

// Trials that skip the briefing also skip its call to Activate(). Discard
// the previous map's hover and start with the current local preference.
void restore_tooltips()
{
    if (!ToolTips) return;
    ToolTips->Activate(false);
    if (Options.ToolTips) ToolTips->Activate(true);
}

// A paused match won't reach Main_Loop's next tactical draw.
bool refresh_map(bool check)
{
    if (!MainWindow || !GameActive || !TacticalActive) return true;
    const auto before = ra2::window::presentations();
    Map.Flag_To_Redraw(GS_REDRAW_ALL);
    Map.Render();
    return !check || ra2::window::presentations() != before;
}

struct Controls {
    Action action = Action::none;
    bool ready = true;
    bool network = false, skirmish = false, host = false, testing = false, field = false;
    bool enemy_view = false, move_camera = false, base_battle = false;
    int camera_slot = 0;
    int pan_x = 0, pan_y = 0;
    bool follow_recording = false;
    std::unique_ptr<ra2::factory::Panel> workshop;
    bool engine_sidebar = false, custom_mission = false;
    ra2::game::Minimap minimap;
    ra2::trial::Recording recording;
    ra2::trial::Results results;
    std::unique_ptr<ra2::game::LanChat> chat;
    ra2::game::LanDiplomacy diplomacy;
    ra2::game::LanSpeed lan_speed;
    std::unique_ptr<ra2::trial::Campaign> campaign;
    const char* outcome = nullptr;
    bool paused = false, closing = false;
    bool test_paused_menu = false;
    int paused_dialogs = 0;
    bool panel_pending = false;
    unsigned last_map = 0;
    int saved = -1;
    const char* note = nullptr;
    Uint64 expires = 0, idle_refresh = 0;
    int menus = 0;
    bool (*previous)(MSG&) = Message_Intercept_Handler;
    const int height = VisibleRect.Height;
    std::vector<Color> panel = std::vector<Color>(width * height);
    // The engine owns the decoder and the queue. Its output must survive
    // redraws of both SidebarSurface and the Linux minimap on the next tick.
    struct Transmission {
        static constexpr int w = 140, h = 108, y = 46;
        std::array<Color, w*h> frame{};
        BSurface screen{w, h, sizeof(Color), frame.data()};
        void draw(Canvas c) const
        {
            c.box(0, y, c.width, 110, dark);
            for (int row = 0; row < h; ++row)
                std::copy_n(frame.data()+row*w, w, c.pixels+(y+1+row)*c.pitch+(c.width-w)/2);
        }
    };
    std::unique_ptr<Transmission> transmission;
    bool on_air() const { return transmission && Has_Ingame_Movies() && Map.Is_Playing_Movie(); }
    static inline Controls* active;

    Controls()
    {
        active = this;
        // The generated UI shapes are one-frame test samples, not button animations.
        OwnerDraw::UseTemplateControls = true;
        Message_Intercept_Handler = receive;
        ra2::window::set_panel(panel.data(), width, height);
    }
    ~Controls()
    {
        if (transmission) {
            Stop_Ingame_Movie();
            ra2::movie::cutscene = nullptr;
            ra2::movie::transmission = nullptr;
        }
        ra2::window::set_panel(nullptr);
        Message_Intercept_Handler = previous;
        OwnerDraw::UseTemplateControls = false;
        active = nullptr;
    }

    void camera_key(unsigned key)
    {
        const int slots = base_battle ? Session.MaxPlayers : 2;
        camera_slot = key == VK_TAB ? (camera_slot + 1) % slots : key == VK_END ? 1 : 0;
        enemy_view = camera_slot != 0;
        move_camera = true;
    }

    bool has_briefing() const { return !network && !base_battle && (engine_sidebar || campaign); }

    bool stopped() const { return paused || ready || outcome; }
    bool can_save() const { return !outcome && Frame >= 4; }

    bool pending_exit() const
    {
        // The original abort dialog queues EXIT for the next game tick.
        // A paused local game will not run that tick until the user resumes.
        if (network || !stopped() || !PlayerPtr) return false;
        for (int i = 0; i < OutList.Count; ++i)
            if (OutList[i].Type == EventClass::EXIT && OutList[i].ID == PlayerPtr->HeapID) return true;
        return false;
    }

    // The two radar buttons change jobs during base battles and replays.
    // Use the same choice for input, drawing and the engine's hover text.
    struct RadarButton {
        enum Job { briefing, options, home, next_base, toggle, advance, quit, finished } job;
        const char* label;
        const char* tip;
    };

    RadarButton radar_button(bool right) const
    {
        using B = RadarButton;
        const B toggle{B::toggle, paused ? "RESUME" : "PAUSE", paused ? "Tip:ResumeGame" : "Tip:PauseGame"};
        const B exit{B::quit, "EXIT", "Tip:ExitGame"};
        if (recording.playback()) {
            if (right) return exit;
            if (recording.complete()) return {B::finished, "REPLAY", "Tip:ReplayFinished"};
            return toggle;
        }
        if (!right) {
            if (base_battle) return {B::home, "HOME", "Tip:HomeBase"};
            return {B::briefing, "F1 BRIEFING", "Tip:BriefingButton"};
        }
        if (network && base_battle) return {B::next_base, "NEXT BASE", "Tip:NextBase"};
        if (!recording.active()) return {B::options, "OPTIONS", "Tip:OptionsButton"};
        if (!outcome) return toggle;
        if (campaign && campaign->next()) return {B::advance, "NEXT", "Tip:NextMission"};
        return exit;
    }

    void draw_radar_buttons(Canvas c) const
    {
        for (const bool right : {false, true}) {
            const auto button = radar_button(right);
            const bool overlay = recording.playback() || (right && recording.active() && !network);
            if (overlay) c.box(right ? 84 : 6, 22, right ? 64 : 66, 18, rgb(0x283e45));
            const int x = overlay ? (right ? 90 : 12) : (right ? 94 : 10);
            c.label(x, 26, button.label, button.job == RadarButton::finished ? muted : paper, 1);

            // RadarClass registers 242 and 243 again on a map or resolution
            // change. Keep the original region and the hover timer when possible.
            ToolTip tip;
            if (!ToolTips || !ToolTips->Find(right ? 243 : 242, &tip) ||
                tip.Text == reinterpret_cast<int>(button.tip)) continue;
            ToolTips->Remove(tip.ID);
            tip.Text = reinterpret_cast<int>(button.tip);
            ToolTips->Add(&tip);
        }
    }

    bool sidebar_buttons(const MSG& msg)
    {
        if (msg.message != WM_LBUTTONDOWN && msg.message != WM_LBUTTONDBLCLK) return false;
        const Point2D p(short(LOWORD(msg.lParam)) - TacticalRect.Width, short(HIWORD(msg.lParam)));
        const bool right = OptionsButtonRect.Is_Point_Within(p);
        if (!right && !BriefingButtonRect.Is_Point_Within(p)) return false;
        switch (radar_button(right).job) {
        case RadarButton::home: camera_key(VK_HOME); break;
        case RadarButton::next_base: camera_key(VK_TAB); break;
        case RadarButton::briefing:
            if (!stopped() || !has_briefing()) return false;
            SpecialDialog = briefing_dialog;
            break;
        case RadarButton::options:
            if (!stopped() || network) return false;
            SpecialDialog = SDLG_OPTIONS;
            break;
        case RadarButton::toggle: action = Action::pause; break;
        case RadarButton::advance: action = Action::advance; break;
        case RadarButton::quit: action = Action::quit; break;
        case RadarButton::finished: break;
        }
        return true;
    }

    bool result_input(const MSG& msg)
    {
        using Button = ra2::trial::Results::Button;
        auto toggle = [&] {
            results.toggle();
            if (!results.visible) ra2::window::set_panel(panel.data(), width, height);
        };
        if ((msg.message == WM_KEYDOWN || msg.message == WM_KEYUP) && msg.wParam == VK_F2) {
            if (msg.message == WM_KEYDOWN && !(msg.lParam & (1u << 30))) toggle();
            return true;
        }
        if (msg.message == WM_KILLFOCUS || msg.message == WM_CANCELMODE) results.pressed = Button::none;
        if (msg.message < WM_MOUSEMOVE || msg.message > WM_MOUSEWHEEL) return false;
        if (!results.visible) {
            if (msg.message == WM_LBUTTONDOWN && short(LOWORD(msg.lParam)) >= VisibleRect.Width - width &&
                short(HIWORD(msg.lParam)) >= height - 31) {
                toggle();
                return true;
            }
            return false;
        }
        const auto target = results.point(short(LOWORD(msg.lParam)), short(HIWORD(msg.lParam)));
        if (msg.message == WM_LBUTTONDOWN) results.pressed = target;
        if (msg.message == WM_LBUTTONUP) {
            if (results.pressed == target) {
                if (target == Button::field) toggle();
                if (target == Button::restart) action = Action::restart;
                if (target == Button::leave) action = Action::quit;
            }
            results.pressed = Button::none;
        }
        return true;
    }

    static bool receive(MSG& msg)
    {
        auto& self = *active;
        if (msg.hwnd == MainWindow && msg.message != WM_TIMER) self.idle_refresh = 0;
        const bool down = msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN;
        if (msg.hwnd == MainWindow && !g_DialogCount) {
            // Only the viewer consumes these repeats. Do not deliver arrow
            // presses to the engine's scrolling or unit command handlers.
            if (self.recording.playback() && msg.message == WM_KEYDOWN &&
                    msg.wParam >= VK_LEFT && msg.wParam <= VK_DOWN && !self.results.visible) {
                self.pan_x += (msg.wParam == VK_RIGHT) - (msg.wParam == VK_LEFT);
                self.pan_y += (msg.wParam == VK_DOWN) - (msg.wParam == VK_UP);
                self.follow_recording = false;
                return true;
            }
            // A modifier can be released first (Ctrl+D, Alt+1). Route repeats
            // and releases by the original press, before any panel shortcuts.
            if (msg.message == WM_KEYUP || msg.message == WM_SYSKEYUP || (down && (msg.lParam & (1u << 30))))
                return !ra2::window::game_key_held(msg.wParam) || (self.previous && self.previous(msg));
            if (msg.message == WM_ACTIVATEAPP && !msg.wParam) {
                self.minimap.reset();
                self.results.pressed = ra2::trial::Results::Button::none;
            }
        }
        if (auto* lobby = ra2::game::LanLobby::get(); lobby && lobby->receive(msg)) return true;
        if (self.chat && self.chat->receive(msg)) return true;
        if (self.chat && msg.hwnd == MainWindow && !self.ready && !g_DialogCount && !self.results.available()) {
            // Freeze orders before dispatching diplomacy and sidebar clicks.
            if (auto* save = ra2::game::LanSave::current(); save && save->input(msg)) return true;
        }
        if (self.chat && self.diplomacy.receive(msg)) return true;
        if (msg.hwnd == MainWindow && self.network && self.ready) {
            // The LAN wait loop watches the window's lifetime.
            if (msg.message == WM_KEYDOWN && (msg.wParam == VK_ESCAPE || msg.wParam == VK_F12)) {
                PostMessageA(MainWindow, WM_CLOSE, 0, 0);
                return true;
            }
            return self.previous && self.previous(msg);
        }
        if (msg.hwnd == MainWindow && msg.message == WM_CLOSE) {
            self.closing = true;
            self.action = Action::quit;
            GameInFocus = true; // allow the game loop to leave its focus wait
            return true;
        }
        if (msg.hwnd == MainWindow && !g_DialogCount) {
            // Capture is a local action, even in a paused or recorded game.
            // Keep the keystroke out of the replay and network command stream.
            if (down && ra2::game::TrialShortcuts::screen_capture_key(msg.wParam)) {
                self.flash(ra2::game::capture_screen() ? "PCX SAVED" : "PCX FAILED");
                return true;
            }
            if (self.results.available() && self.result_input(msg)) return true;
            if (self.engine_sidebar && self.sidebar_buttons(msg)) return true;
            if (self.recording.playback()) {
                // Playback consumes the engine event stream. Viewer input
                // may pause or leave it, never post another game command.
                if (!self.results.visible && self.minimap.receive(msg)) return true;
                if (msg.message == WM_KEYDOWN || msg.message == WM_KEYUP) {
                    if (msg.message == WM_KEYDOWN && !(msg.lParam & (1u << 30))) {
                        if (msg.wParam == VK_ESCAPE || msg.wParam == VK_F12) self.action = Action::quit;
                        if (msg.wParam == 'V' && !self.results.visible) {
                            self.follow_recording = true;
                            self.pan_x = self.pan_y = 0;
                            self.minimap.reset();
                        }
                        if (msg.wParam == VK_SPACE && !self.recording.complete()) self.action = Action::pause;
                        if ((msg.wParam == VK_OEM_PERIOD || msg.wParam == VK_DECIMAL) &&
                            !self.recording.complete()) self.action = Action::step;
                        if (msg.wParam == VK_OEM_PLUS || msg.wParam == VK_ADD) self.recording.change_rate(1);
                        if (msg.wParam == VK_OEM_MINUS || msg.wParam == VK_SUBTRACT) self.recording.change_rate(-1);
                    }
                    return true;
                }
                if (msg.message >= WM_MOUSEMOVE && msg.message <= WM_MOUSEWHEEL) return true;
            }
            if (self.chat && self.lan_speed.receive(msg)) return true;
            // The trial panel handles plain keys. Ctrl+number and modified
            // bindings such as Ctrl+R belong to the original command list.
            if ((msg.message == WM_KEYDOWN || msg.message == WM_KEYUP) &&
                (GetKeyState(VK_CONTROL) < 0 || GetKeyState(VK_SHIFT) < 0 || GetKeyState(VK_MENU) < 0))
                return self.previous && self.previous(msg);
            if (self.has_briefing() &&
                    (msg.message == WM_KEYDOWN || msg.message == WM_KEYUP) && msg.wParam == VK_F1) {
                if (msg.message == WM_KEYDOWN && !(msg.lParam & (1u << 30))) SpecialDialog = briefing_dialog;
                return true;
            }
            if (self.on_air()) {
                if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
                    self.action = Action::skip_movie;
                    return true;
                }
                if (msg.message == WM_KEYDOWN && msg.wParam == 'M') return true;
                if (msg.message >= WM_MOUSEFIRST && msg.message <= WM_MOUSELAST &&
                    msg.message != WM_MOUSEMOVE && msg.message != WM_MOUSEWHEEL &&
                    msg.message != WM_LBUTTONUP && msg.message != WM_RBUTTONUP &&
                    short(LOWORD(msg.lParam)) >= VisibleRect.Width-width &&
                    short(HIWORD(msg.lParam)) >= Transmission::y && short(HIWORD(msg.lParam)) < Transmission::y+110)
                    return true;
            } else if (self.minimap.receive(msg)) return true;
            // The sidebar and production panel act on press. Only release a
            // button in the engine if it saw the press, even after Alt+Tab.
            if (msg.message == WM_LBUTTONUP || msg.message == WM_RBUTTONUP)
                return !ra2::window::game_key_held(msg.message == WM_LBUTTONUP ? VK_LBUTTON : VK_RBUTTON) ||
                       (self.previous && self.previous(msg));
            if (msg.message == WM_LBUTTONDOWN) self.ready = false;
            if (self.workshop && !self.outcome && self.workshop->receive(msg, self.engine_sidebar)) return true;
            if (msg.message == WM_KEYDOWN || msg.message == WM_KEYUP) {
                if (self.base_battle && (msg.wParam == 'D' || msg.wParam == 'A')) {
                    if (!self.outcome && msg.message == WM_KEYDOWN && !(msg.lParam & (1u << 30))) {
                        if (msg.wParam == 'A')
                            self.flash(ra2::factory::select_army() ? "TROOPS SELECTED" : "NO TROOPS");
                        else if (ra2::factory::deploy()) self.ready = false;
                        else self.flash("CANNOT DEPLOY HERE");
                    }
                    return true;
                }
                if ((!self.workshop || self.base_battle) &&
                        (msg.wParam == VK_HOME || msg.wParam == VK_END || msg.wParam == VK_TAB)) {
                    if (msg.message == WM_KEYDOWN && !(msg.lParam & (1u << 30))) {
                        self.camera_key(msg.wParam);
                    }
                    return true;
                }
                Action next = Action::none;
                switch (msg.wParam) {
                case VK_RETURN:
                    if (self.campaign && self.outcome && self.campaign->next()) next = Action::advance;
                    break;
                case VK_SPACE: next = Action::pause; break;
                case VK_F5: next = Action::save; break;
                case VK_F9: next = Action::load; break;
                case VK_F6: next = Action::save_disk; break;
                case VK_F10: next = Action::load_disk; break;
                case VK_F7: next = Action::save_named; break;
                case VK_F8: next = Action::load_named; break;
                case 'R': next = Action::restart; break;
                case VK_F12: next = Action::quit; break;
                case VK_ESCAPE:
                    if (self.network || self.outcome) next = Action::quit;
                    else if (self.recording.active()) next = Action::pause;
                    break;
                }
                if (next != Action::none) {
                    if (self.network && next != Action::quit) return true;
                    if (self.recording.active() && (next == Action::restart ||
                            next == Action::load || next == Action::load_disk || next == Action::load_named)) {
                        self.flash("NO LOAD OR RESTART");
                        return true;
                    }
                    if (msg.message == WM_KEYDOWN && !(msg.lParam & (1u << 30))) {
                        if ((next == Action::save || next == Action::save_disk || next == Action::save_named) &&
                            !self.can_save())
                            self.flash(self.outcome ? "MISSION OVER - NO SAVE" : "WAIT TO SAVE");
                        else self.action = next;
                    }
                    return true;
                }
                if (msg.wParam == VK_ESCAPE && msg.message == WM_KEYDOWN && (self.paused || self.ready)) {
                    SpecialDialog = SDLG_OPTIONS;
                    return true;
                }
            }
        }
        return self.previous && self.previous(msg);
    }

    bool camera()
    {
        if (recording.playback()) {
            auto& view = recording.camera;
            if (follow_recording) {
                follow_recording = view.detached = false;
                if (view.valid) TacticalMap->Set_Tactical_Position(Point2D(view.x, view.y));
            } else if (minimap.move_camera()) {
                view.detached = true;
            } else if (pan_x || pan_y) {
                auto p = TacticalMap->Get_Tactical_Position();
                p.X += 48 * std::clamp(pan_x, -16, 16);
                p.Y += 48 * std::clamp(pan_y, -16, 16);
                TacticalMap->Set_Tactical_Position(p);
                view.detached = true;
            } else return true;
            pan_x = pan_y = 0;
            idle_refresh = 0;
            return refresh_map(testing);
        }
        if ((workshop && workshop->focus_harbor()) || minimap.move_camera()) {
            move_camera = false;
            return refresh_map(testing);
        }
        if (!move_camera) return true;
        move_camera = false;
        if (base_battle) {
            // Unexplored enemies may have moved. Visit the public start
            // point, not their current position.
            const int player = network ? ra2::game::LanLobby::get()->seats.seat(camera_slot) : camera_slot;
            if (enemy_view && Rule->Shroud) {
                TacticalMap->Set_Tactical_Position(Scen->Get_Waypoint_Coord(ra2::trial::start_point(player)));
                return refresh_map(testing);
            }
            const auto target = ra2::factory::base_at(player);
            if (target.x || target.y) {
                TacticalMap->Set_Tactical_Position(Map[Cell(target.x, target.y)].Center_Coord());
                return refresh_map(testing);
            }
            return true;
        }
        for (int i = 0; i < Units.Count(); ++i) {
            if ((Units[i]->House != PlayerPtr) == enemy_view) {
                TacticalMap->Set_Tactical_Position(Units[i]->PositionCoord);
                return refresh_map(testing);
            }
        }
        return true;
    }

    std::vector<std::string> order_hint{"S STOP   G GUARD"};
    void update_keys()
    {
        order_hint = ra2::game::order_hints(ra2::game::Shortcuts::capture(), width - 16);
    }

    bool menu(bool self_test, ra2::trial::SlotChoice* slot = nullptr, SlotMode mode = SlotMode::none)
    {
        if (workshop) workshop->hide();
        const int wide = VisibleRect.Width;
        // Freeze the visible battlefield once per dialog. Copying the
        // primary surface excludes the sidebar and any placement guides.
        std::vector<Color> backdrop(wide * height, dark);
        if (VisibleSurface && GameActive && TacticalActive) {
            BSurface copy(wide, height, sizeof(Color), backdrop.data());
            const bool cursor = MouseCursor && MouseCursor->Is_Captured() && !MouseCursor->Is_Hidden();
            if (cursor) MouseCursor->Hide_Mouse();
            const bool copied = copy.Blit_From(*VisibleSurface);
            if (cursor) MouseCursor->Show_Mouse();
            // Darken RGB565 components independently so labels stay legible.
            if (copied)
                for (auto& pixel : backdrop) pixel = ((pixel & 0xe79c) >> 2) + rgb(0x08121b);
        }
        Canvas background{backdrop.data(),wide,wide,height};
        const int edge = (wide - 800) / 2 + 624;
        background.box(edge, 0, wide - edge, height, rgb(0x121f2b));
        background.box(edge, 0, 1, height, border);
        ra2::window::set_panel(backdrop.data(),wide,height);
        bool ok = true;
        if (slot) *slot = ra2::trial::choose_slot(mode, self_test, closing);
        else if (test_paused_menu) {
            if (!paused) ok = false;
            else if (!paused_dialogs) ok = SpecialDialog == briefing_dialog && exercise_briefing();
            else ok = SpecialDialog == SDLG_OPTIONS && exercise_paused_menu(paused_dialogs == 2);
            ++paused_dialogs;
        }
        else if (self_test && SpecialDialog == briefing_dialog) ok = exercise_briefing();
        else if (self_test && !std::getenv("RA2_TEST_SLOT_MENU")) ok = exercise_mission_menu(menus++ != 0);
        else {
            switch (ra2::trial::options_menu(self_test, can_save())) {
            case SlotMode::save: action = Action::save_named; break;
            case SlotMode::load: action = Action::load_named; break;
            case SlotMode::erase: action = Action::delete_named; break;
            case SlotMode::none: break;
            }
        }
        ra2::window::set_panel(panel.data(), width, height);
        idle_refresh = 0;
        return ok && (closing || refresh_map(self_test));
    }

    void flash(const char* text)
    {
        note = text;
        expires = SDL_GetTicks() + 2500;
        idle_refresh = 0;
    }

    bool present(Color* surface = nullptr)
    {
        const int span = surface ? VisibleRect.Width : width;
        if (!surface) {
            surface = panel.data();
            if (results.available()) {
                Canvas c{surface, width, width, height};
                c.box(1, height - 31, width - 1, 31, dark);
                c.label(16, height - 22, "F2 RESULTS", amber);
            }
        }
        // The trial sidebar covers the right edge of DirectDraw's primary
        // surface. Continue the same cursor frame across that seam.
        auto* cursor = static_cast<WWMouseClass*>(MouseCursor);
        if (GameInFocus && cursor && cursor->Is_Captured() && !cursor->Is_Hidden() && cursor->Image && MouseDrawer) {
            Rect r = cursor->SavedRegion;
            r.X -= VisibleRect.Width - span;
            if (r.Is_Valid() && r.X < span && r.X + r.Width > 0) {
                auto* pixels = cursor->Image->Get_Data(cursor->ShapeNumber);
                if (pixels) {
                    BSurface dest(span, height, sizeof(Color), surface);
                    BSurface src(r.Width, r.Height, 1, pixels);
                    Blit_Block(dest, *MouseDrawer, src, src.Get_Rect(), Point2D(r.X, r.Y), dest.Get_Rect());
                }
            }
        }
        // A map update presents the attached sidebar with the same SDL
        // frame. Avoid presenting the previous map a second time first.
        return panel_pending || ra2::window::repaint();
    }

    bool pace(Uint64 start)
    {
        // The engine can skip a draw on an unchanged battlefield. In that
        // case the panel still needs to show the new frame, order or cursor.
        if (panel_pending && MainWindow && ra2::window::presentations() == last_map &&
            !ra2::window::repaint()) return false;
        panel_pending = false;
        if (testing || paused) return true;
        // GameSpeed zero normally has no delay at all. Bound the interactive
        // loop even at maximum speed. The viewer has its own local clock.
        const int fps = recording.playback() ? recording.frames_per_second() :
                        network ? ra2::game::LanSpeed::limit() : 60;
        const auto end = start + SDL_NS_PER_SECOND / fps;
        const auto now = SDL_GetTicksNS();
        if (end > now) SDL_DelayNS(end - now);
        return true;
    }

    void movie(VQType id, const char* kind)
    {
        if (recording.playback() || id < 0 || id >= Movies.Count() || !MainWindow || closing) return;
        // The game stops drawing once a mission ends. Keep the last battle
        // frame, including the map under our panel, across the movie.
        BSurface frame(VisibleRect.Width, height, sizeof(Color));
        const bool restore = outcome && frame.Blit_From(*VisibleSurface);
        if (workshop) workshop->hide();
        ra2::window::set_panel(nullptr);
        Message_Intercept_Handler = previous;
        const auto before = ra2::window::presentations();
        Play_Movie(id, THEME_NONE, true, true, true);
        const unsigned shown = ra2::window::presentations() - before;
        if (testing || shown <= 2)
            std::printf("ra2: mission movie %s %s, %u presentations\n", kind, Movies[id], shown);
        Message_Intercept_Handler = receive;
        ra2::window::set_panel(panel.data(), width, height);
        if (restore && MainWindow) {
            HiddenSurface->Blit_From(frame);
            VisibleSurface->Blit_From(*HiddenSurface);
        }
        idle_refresh = 0;
    }

    bool show_results()
    {
        if (workshop) workshop->hide();
        const int humans = network ? ra2::game::LanLobby::get()->seats.count : 1;
        std::array<std::string, 8> local;
        const auto* names = network && !recording.playback() ? &ra2::game::LanLobby::get()->display_names : nullptr;
        if (!network && !recording.playback() && ra2::trial::configured_battle()) {
            if (auto* name = std::getenv("RA2_TRIAL_SOLO_NAME")) {
                local[0] = name;
                names = &local;
            }
        }
        if (!results.collect(humans, !network && !recording.active(), testing, names)) return false;
        idle_refresh = 0;
        return draw();
    }

    bool draw(bool advancing = false)
    {
        panel_pending = advancing;
        last_map = ra2::window::presentations();
        // Main_Loop normally polls the pointer. Keep its software cursor
        // responsive while the trial waits without advancing a game frame.
        if (GameInFocus && ((ready && Frame >= 4) || paused || outcome || recording.complete()))
            Process_Mouse_Unthreaded();
        if (results.visible) {
            auto* surface = results.draw(outcome);
            return ra2::window::set_panel(surface, VisibleRect.Width, height) && present(surface);
        }
        Canvas c{panel.data(), width, width, height};
        if (chat && diplomacy.draw(c)) return present();
        using Panel = ra2::trial::Recording::Panel;
        if (campaign && !workshop) {
            const char* message = note && SDL_GetTicks() < expires ? note : nullptr;
            campaign->draw(c,ready,paused,outcome,message);
            recording.draw(c, Panel::scout, paused, message ? message : outcome);
            minimap.draw(c,message);
            return present();
        }
        if (workshop) {
            if (engine_sidebar) {
                const char* status = note && SDL_GetTicks() < expires ? note : outcome;
                if (!workshop->draw_engine(c, paused, status, custom_mission,
                                           campaign ? campaign->number() : 0, campaign ? campaign->total() : 0)) return false;
                recording.draw(c, Panel::sidebar, paused, status, outcome != nullptr);
                draw_radar_buttons(c);
                if (on_air()) {
                    minimap.reset();
                    transmission->draw(c);
                } else minimap.draw(c);
                return present();
            }
            workshop->draw(c, paused, note && SDL_GetTicks() < expires ? note : outcome);
            recording.draw(c, Panel::factory, paused, note && SDL_GetTicks() < expires ? note : outcome);
            minimap.draw(c);
            return present();
        }
        c.box(0, 0, width, height, dark);
        c.box(0, 0, 1, height, border);
        c.box(16, 22, 34, 3, cyan);
        c.label(16, 38, "SCOUT TRIAL", paper);
        c.label(16, 65, network ? host ? "HOST / RED" : "JOIN / BLUE" :
                         skirmish ? "SKIRMISH" : "ENGINE TEST", muted, 1);
        char label[48];
        std::snprintf(label, sizeof(label), "FRAME %d", Frame);
        c.label(16, 89, label, muted, 1);
        int health[2] = {};
        for (int i = 0; i < Units.Count(); ++i) {
            auto* unit = Units[i];
            health[unit->House != PlayerPtr] = std::clamp(unit->Strength, 0, 120);
        }
        const bool player_blue = network ? !host : skirmish && Session.PrefColor == 1;
        for (int n = 0; n <= 1; ++n) {
            const int y = 126 + 58*n;
            const bool blue = bool(n) != player_blue;
            const Color ink = blue ? rgb(0x77b5fa) : rgb(0xf88879);
            c.label(16, y, n ? blue ? "BLUE SCOUT" : "RED SCOUT" : "YOUR SCOUT", ink, 1);
            std::snprintf(label, sizeof(label), "%d", health[n]);
            c.label(130, y, label, paper, 1);
            c.box(16, y+21, 136, 7, border);
            c.box(16, y+21, 136*health[n]/120, 7, ink);
        }
        const char* status = outcome ? outcome : !health[0] ? "TRIAL LOST" : !health[1] ? "TRIAL WON" :
            ready ? "READY TO START" : paused ? "PAUSED" : "BATTLE ACTIVE";
        c.box(1, 235, width-1, 50, rgb(0x152d35));
        c.label(16, 247, status, cyan, 1);
        c.label(16, 267, Scen->GlobalFlags[12].Value ? "TRIGGER ON" : "TRIGGER OFF", muted, 1);
        int y = 311;
        // Leave room for up to ten other hints above the separator at y=532.
        const int spacing = 210 / (9 + int(order_hint.size()));
        auto help = [&](const char* text) {
            c.label(16, y, text, paper, 1);
            y += spacing;
        };
        if (ready) help(player_blue ? "CLICK BLUE TO START" : "CLICK RED TO START");
        else help(player_blue ? "SELECT BLUE SCOUT" : "SELECT RED SCOUT");
        help("CLICK GROUND TO MOVE");
        help(player_blue ? "CLICK RED TO ATTACK" : "CLICK BLUE TO ATTACK");
        help("RIGHT CLICK DESELECT");
        for (const auto& text : order_hint) help(text.c_str());
        help("CTRL + 1-0  SET GROUP");
        help("1-0  RECALL GROUP");
        if (field) help("TAB SWITCH VIEW");
        c.box(16, 532, 136, 1, border);
        if (network && !recording.playback()) {
            recording.draw(c, Panel::scout, false, nullptr);
            help(ra2::game::LanChat::beacon_hint());
            help(ra2::game::LanChat::hint());
            c.label(16, 550, "F12 OR ESC TO LEAVE", amber, 1);
            std::snprintf(label, sizeof(label), "%s   %d FPS",
                          Session.Am_I_Master() ? "+/-" : "LAN", ra2::game::LanSpeed::limit());
            c.label(16, 574, note && SDL_GetTicks() < expires ? note : label, muted, 1);
        } else if (recording.active()) {
            recording.draw(c, Panel::scout, paused, note && SDL_GetTicks() < expires ? note : outcome);
        } else if (outcome) {
            help("PRESS R TO START AGAIN");
            help("F12 OR ESC TO LEAVE");
            if (saved >= 0) c.label(16, 550, "F9 LOAD", amber, 1);
            c.label(16, 574, note && SDL_GetTicks() < expires ? note : "F10 LOAD DISK", muted, 1);
        } else {
            help("SPACE PAUSE / PLAY");
            help("ESC  GAME OPTIONS");
            help("R RESTART  F12 EXIT");
            c.label(16, 537, "F5/F9 QUICK SAVE/LOAD", amber, 1);
            c.label(16, 555, "F7 SAVE   F8 LOAD", paper, 1);
            c.label(16, 574, note && SDL_GetTicks() < expires ? note : "F6/F10 DISK SAVE/LOAD", muted, 1);
        }
        minimap.draw(c, note && SDL_GetTicks() < expires ? note : nullptr);
        return present();
    }
};

bool click(const Coord& coord, Uint8 button = SDL_BUTTON_LEFT)
{
    Point2D p;
    return TacticalMap->Coord_To_Pixel(coord, p) &&
           ra2::events::push_click(SDL_Point{p.X + TacticalRect.X, p.Y + TacticalRect.Y}, button);
}

bool control(bool down)
{
    SDL_Event event{};
    event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    event.key.scancode = SDL_SCANCODE_LCTRL;
    event.key.down = down;
    return SDL_PushEvent(&event);
}

// Script the same controls a player uses, including a save during movement.
struct Exercise {
    int stage = 0;
    bool hovered = false;
    bool input(const Controls& controls)
    {
        using ra2::events::push_key;
        if (stage < 12 && Units.Count() != 2) return false;
        switch (stage) {
        case 0:
            if (Frame != 4) break;
            if (!hovered) {
                hovered = true;
                SDL_Event event{};
                event.type = SDL_EVENT_MOUSE_MOTION;
                if (auto* window = SDL_GetKeyboardFocus()) event.motion.windowID = SDL_GetWindowID(window);
                return ra2::window::to_window(678.5f, 272.5f, &event.motion.x, &event.motion.y) && SDL_PushEvent(&event);
            }
            ++stage;
            return controls.ready && Get_Mouse_X() == 678 && Get_Mouse_Y() == 272 && click(Units[0]->PositionCoord);
        case 1: if (Frame == 9) { ++stage; return Units[0]->IsSelected && control(true); } break;
        case 2: if (Frame == 10) { ++stage; return push_key(SDL_SCANCODE_1); } break;
        case 3: if (Frame == 11) { ++stage; return control(false); } break;
        case 4: if (Frame == 15) { ++stage; return Units[0]->Group == 0 && click(Units[0]->PositionCoord, SDL_BUTTON_RIGHT); } break;
        case 5: if (Frame == 19) { ++stage; return !CurrentObject.Count() && push_key(SDL_SCANCODE_1); } break;
        case 6: if (Frame == 24) { ++stage; return Units[0]->IsSelected && click(Cell(16,18).As_Coord()); } break;
        case 7: if (Frame == 35) { ++stage; return Units[0]->Get_Mission() == MISSION_MOVE && push_key(SDL_SCANCODE_SPACE); } break;
        case 8: ++stage; return controls.paused && push_key(SDL_SCANCODE_F5);
        case 9: ++stage; return Frame == controls.saved && push_key(SDL_SCANCODE_SPACE);
        case 10: if (Frame == 46) { ++stage; return push_key(SDL_SCANCODE_S); } break;
        case 11: if (Frame == 58) { ++stage; return !Units[0]->NavCom && push_key(SDL_SCANCODE_F9); } break;
        case 12: ++stage; return Frame == controls.saved && Units.Count() == 2 &&
            Units[0]->Group == 0 && Units[0]->NavCom && Units[0]->Get_Mission() == MISSION_MOVE && push_key(SDL_SCANCODE_SPACE);
        case 13: if ((Frame == 75 && controls.menus == 0) || (Frame == 106 && controls.menus == 1))
                     return push_key(controls.paused ? SDL_SCANCODE_ESCAPE : SDL_SCANCODE_SPACE);
                 if (controls.paused) return push_key(SDL_SCANCODE_SPACE);
                 if (Frame == 145) { ++stage; return push_key(SDL_SCANCODE_1); } break;
        case 14: if (Frame == 154) { ++stage; return Units.Count() == 2 && Units[0]->IsSelected && click(Units[1]->PositionCoord); } break;
        case 15: if (Frame == 300) { ++stage; return Units.Count() == 1 && push_key(SDL_SCANCODE_R); } break;
        case 16: if (Frame == 4) { ++stage; return Units.Count() == 2 && Units[0]->Strength == 120 && push_key(SDL_SCANCODE_F12); } break;
        }
        return Frame <= 300;
    }
};

struct SkirmishExercise {
    int stage = 0;
    bool input(const Controls& controls)
    {
        using ra2::events::push_key;
        if (stage < 8 && Units.Count() != 2) return false;
        switch (stage) {
        case 0: if (Frame == 4) { ++stage; return controls.ready && click(Units[0]->PositionCoord); } break;
        case 1: if (Frame == 10) { ++stage; return Units[0]->IsSelected && click(Units[1]->PositionCoord); } break;
        case 2: if (Frame == 35) { ++stage; return push_key(SDL_SCANCODE_SPACE); } break;
        case 3: ++stage; return controls.paused && push_key(SDL_SCANCODE_F5);
        case 4: ++stage; return Frame == controls.saved && push_key(SDL_SCANCODE_SPACE);
        case 5: if (Frame == 60) { ++stage; return push_key(SDL_SCANCODE_F9); } break;
        case 6: ++stage; return controls.paused && Frame == controls.saved && push_key(SDL_SCANCODE_ESCAPE);
        case 7: ++stage; return controls.paused && controls.menus == 1 && push_key(SDL_SCANCODE_SPACE);
        case 8: if (controls.outcome) {
                    ++stage;
                    return controls.results.visible && PlayerWins && Units.Count() == 1 && Units[0]->House == PlayerPtr &&
                           Units[0]->Strength > 0 && push_key(SDL_SCANCODE_F2);
                } break;
        case 9: ++stage; return !controls.results.visible && push_key(SDL_SCANCODE_F2);
        case 10: ++stage; return controls.results.visible && push_key(SDL_SCANCODE_R);
        case 11: if (Frame == 4) {
                    ++stage;
                    return controls.ready && !controls.outcome && !controls.results.available() && Units.Count() == 2 &&
                           Units[0]->Strength == 120 && push_key(SDL_SCANCODE_SPACE);
                 } break;
        case 12: if (controls.outcome) {
                     ++stage;
                     return controls.results.visible && PlayerLoses && Units.Count() == 1 && Units[0]->House != PlayerPtr &&
                            Units[0]->Strength > 0 && push_key(SDL_SCANCODE_ESCAPE);
                 } break;
        }
        return Frame <= 600;
    }
};

// Check the camera, input and save continuity on fields where the two
// vehicles start further apart than a single screen.
struct FieldExercise {
    int stage = 0;
    std::array<int, 15> before{};
    std::array<int, 15> snapshot()
    {
        const auto p = TacticalMap->Get_Tactical_Position();
        auto random = Scen->RandomNumber;
        std::array<int, 15> result{p.X, p.Y, int(random())};
        int n = 3;
        for (int i = 0; i < 2; ++i) {
            const auto& unit = *Units[i];
            result[n++] = unit.PositionCoord.X;
            result[n++] = unit.PositionCoord.Y;
            result[n++] = unit.PositionCoord.Z;
            result[n++] = unit.Strength;
            result[n++] = int(unit.Get_Mission());
            result[n++] = unit.TarCom == Units[1 - i];
        }
        return result;
    }
    bool input(const Controls& controls)
    {
        using ra2::events::push_key;
        if (stage < 8 && Units.Count() != 2) return false;
        switch (stage) {
        case 0: if (Frame == 4) { ++stage; return push_key(SDL_SCANCODE_HOME); } break;
        case 1: ++stage; return Frame == 4 && controls.ready && click(Units[0]->PositionCoord);
        case 2: if (Frame == 9) { ++stage; return Units[0]->IsSelected && push_key(SDL_SCANCODE_TAB); } break;
        case 3: if (Frame == 14) { ++stage; return controls.enemy_view && click(Units[1]->PositionCoord); } break;
        case 4: if (Frame == 19) {
                    ++stage;
                    return Units[0]->Get_Mission() == MISSION_ATTACK && Units[0]->TarCom == Units[1] &&
                           push_key(SDL_SCANCODE_HOME);
                } break;
        case 5: if (Frame == 45) { ++stage; return push_key(SDL_SCANCODE_F5); } break;
        case 6: if (Frame == 60) { ++stage; before = snapshot(); return push_key(SDL_SCANCODE_F9); } break;
        case 7: ++stage; return Frame == 45 && controls.paused && push_key(SDL_SCANCODE_SPACE);
        case 8: if (Frame == 60) { ++stage; return Units.Count() == 2 && snapshot() == before; } break;
        case 9: if (controls.outcome) {
                    ++stage;
                    if (!Units.Count())
                        return !std::strcmp(controls.outcome, "DRAW") && push_key(SDL_SCANCODE_F12);
                    return Units.Count() == 1 && (PlayerWins != PlayerLoses) && Units[0]->Strength > 0 &&
                           Units[0]->Strength < 120 &&
                           push_key(SDL_SCANCODE_F12);
                } break;
        }
        return Frame <= 6000;
    }
};

// Save in one real game process, load in another, then return to the
// in-memory quick slot. See trial_store_test.py for the state comparisons.
struct StoreExercise {
    const char* command;
    int stage = 0;
    ra2::factory::CrateExercise supplies{};

    bool input(const Controls& controls)
    {
        using ra2::events::push_key;
        const char* movement = std::getenv("RA2_TEST_MOVEMENT");
        const bool warp = movement && !std::strcmp(movement, "warp");
        const bool tunnel = movement && !std::strcmp(movement, "tunnel");
        const bool guards = controls.base_battle && Session.Options.UnitCount;
        const bool air_battle = controls.base_battle && !guards && ra2::factory::flight();
        const bool sailing = !controls.custom_mission && !controls.base_battle && ra2::factory::naval();
        const bool fleet = controls.base_battle && !guards && !controls.field && ra2::factory::naval() &&
                           !air_battle && !ra2::factory::engineers();
        const bool engineering = controls.workshop && !controls.base_battle && !controls.custom_mission &&
                                 ra2::factory::engineers();
        const bool capture = controls.base_battle && !guards && !controls.field && Session.MaxPlayers == 2 &&
                             !air_battle && ra2::factory::engineers() && !Rule->Shroud;
        const bool moving = controls.base_battle && !controls.field && Session.MaxPlayers == 2 &&
                            Session.Options.MCVRedeploy && !capture && !fleet && !air_battle;
        // Save on the last approach so the engine must reload the crate,
        // award the same bonus, and place its replacement during the trace.
        const bool collect = controls.base_battle && !guards && !controls.field && Session.MaxPlayers == 2 &&
                             Session.Options.Goodies && !capture && !fleet && !air_battle && !moving;
        const bool channel = controls.field && controls.base_battle && !guards && ra2::factory::naval() &&
                             ra2::factory::landing_battle();
        const bool crossing = channel || (fleet && ra2::factory::landing_battle());
        // Save the relief mission after the third capture order, while the
        // engineer is still walking and the first two sites already work.
        const bool relief = controls.custom_mission && std::getenv("RA2_TEST_RELIEF");
        const int save_frame = relief ? 140 : collect ? 225 : moving ? 84 : capture ? ra2::factory::capture_save : engineering ? ra2::factory::engineer_save : sailing ? 300 :
                               crossing ? ra2::factory::crossing_save :
                               fleet ? ra2::factory::fleet_save : air_battle ? 390 : 35;
        // Continue through the ferry's turn, disembarkation and first attack.
        const int voyage = Session.MaxPlayers > 2 ? 700 : 500;
        const int finish = save_frame + (crossing ? voyage : warp || tunnel ? 165 : 35);
        if (Frame > finish + 5) return false;
        const bool named = std::getenv("RA2_TEST_SLOT") != nullptr;
        const bool cancel = named && !std::strcmp(command, "cancel");
        const bool menu = named && std::getenv("RA2_TEST_SLOT_MENU");
        const auto open = [&](SDL_Scancode key) {
            if (!menu) return push_key(key);
            SpecialDialog = SDLG_OPTIONS;
            return true;
        };
        const bool write = cancel || !std::strcmp(command, "write") || !std::strcmp(command, "readonly");
        const bool read = !std::strcmp(command, "read");
        const bool missing_quick = !std::strcmp(command, "missing-quick");
        switch (stage) {
        case 0:
            if (Frame < 4) return true;
            ++stage;
            if (!write) return push_key(SDL_SCANCODE_F5);
            if (collect) return supplies.input(false, true);
            if (controls.base_battle) return push_key(SDL_SCANCODE_D);
            if (controls.custom_mission) return true;
            if (sailing) return ra2::factory::launch_test_boat();
            if (ra2::factory::flight()) return Aircraft.Count() == 1 && click(Aircraft[0]->PositionCoord);
            if (engineering) return ra2::factory::engineer_orders();
            if (controls.workshop) return push_key(SDL_SCANCODE_1);
            return push_key(SDL_SCANCODE_SPACE);
        case 1:
            if (!write) {
                stage = 3;
                if (controls.saved != 4) return false;
                // Only remove the quick slot just created by this self-test
                // in the generated mission's temporary directory.
                if (missing_quick) return std::remove(quick) == 0 && push_key(SDL_SCANCODE_F9);
                return open(named ? SDL_SCANCODE_F8 : SDL_SCANCODE_F10);
            }
            // Exercise the original movement classes on the scout without
            // changing its type or any rules in playable missions.
            if (warp && Frame == 5) {
                return Units[0]->ChronoWarpTo(Map[Cell(16, 18)].Center_Coord());
            }
            if (tunnel && Frame == 32) {
                auto* u = Units[0];
                const Coord dest = Map[Cell(16, 18)].Center_Coord();
                ILocomotionPtr dig(CLSID_TunnelLocomotion);
                if (!dig || FAILED(dig->Link_To_Object(u))) return false;
                u->Locomotion = dig;
                DirType direction;
                direction.Direction(u->PositionCoord, dest);
                u->PrimaryFacing.Set(direction);
                u->Locomotion->Move_To(dest);
                return true;
            }
            if (!controls.custom_mission && !controls.base_battle && ra2::factory::flight() && Frame == 8)
                return Aircraft[0]->IsSelected && click(Map[Cell(14, 17)].Center_Coord());
            if (Frame < save_frame) {
                if (relief) return ra2::factory::relief(false);
                if (collect) return supplies.input(false, true);
                if (moving) return ra2::factory::move_yard();
                if (capture) return ra2::factory::capture_orders();
                if (engineering) return ra2::factory::engineer_orders();
                if (sailing) return ra2::factory::launch_test_boat();
                if (fleet) return ra2::factory::launch_test_fleet();
                return !air_battle || ra2::factory::launch_test_aircraft();
            }
            ++stage;
            return push_key(SDL_SCANCODE_SPACE);
        case 2:
            ++stage;
            return controls.paused && open(named ? SDL_SCANCODE_F7 : SDL_SCANCODE_F6);
        case 3: {
            if (!std::strcmp(command, "chapter") || !std::strcmp(command, "continue-chapter")) {
                if (!controls.campaign || controls.campaign->number() != 2 || !controls.paused ||
                    Frame != 4 || !Scen->GlobalFlags[12].Value) return false;
                if (!std::strcmp(command, "continue-chapter")) {
                    command = nullptr;
                    return push_key(SDL_SCANCODE_SPACE);
                }
                stage = 6;
                return push_key(SDL_SCANCODE_F12);
            }
            if (cancel) {
                stage = 6;
                return controls.paused && Frame == save_frame && !controls.note && push_key(SDL_SCANCODE_F12);
            }
            const char* expected = menu && !std::strcmp(command, "delete") ? "SAVE DELETED" :
                menu && std::strstr(command, "delete") ? "QUICK SAVE OK" :
                named && !std::strcmp(command, "readonly") ? "SAVE READ ONLY" :
                named && !std::strcmp(command, "missing") ? "QUICK SAVE OK" :
                !std::strcmp(command, "write") ? "DISK SAVE OK" :
                read ? "DISK LOAD OK" : !std::strcmp(command, "missing") ? "NO DISK SAVE" :
                (missing_quick || !std::strcmp(command, "reject")) ? "INCOMPATIBLE SAVE" : "DISK UNAVAILABLE";
            if (!controls.note || std::strcmp(controls.note, expected)) {
                std::fprintf(stderr, "ra2: expected %s, got %s\n", expected, controls.note ? controls.note : "no status");
                return false;
            }
            if (missing_quick || !std::strcmp(command, "reject")) {
                stage = 7;
                // A failed load at the briefing leaves the briefing open.
                return Frame <= 6 && !controls.paused && (!controls.ready || push_key(SDL_SCANCODE_SPACE));
            }
            if (!write && !read) {
                stage = 6;
                return Frame <= 6 && !controls.paused && push_key(SDL_SCANCODE_F12);
            }
            ++stage;
            return controls.paused && Frame == save_frame && push_key(SDL_SCANCODE_SPACE);
        }
        case 4: {
            auto random = Scen->RandomNumber;
            std::printf("disk frame %d random %d units %d", Frame, int(random()), Units.Count());
            if (Session.Type == GAME_SKIRMISH) std::printf(" side %d", Session.PrefColor);
            for (int i = 0; i < Units.Count(); ++i) {
                const auto& u = *Units[i];
                std::printf(" unit %d %d %d %d %d", u.PositionCoord.X, u.PositionCoord.Y, u.PositionCoord.Z,
                            u.Strength, int(u.Get_Mission()));
            }
            if (warp || tunnel) {
                const auto& u = *Units[0];
                std::printf(" frozen %d warping %d out %d lock %d moving %d",
                            int(u.IsImmobilized), int(u.BeingWarpedOut), int(u.WarpingOut),
                            u.ChronoLockRemaining, int(u.Locomotion->Is_Moving_Now()));
            }
            if (relief && !ra2::factory::relief_disk()) return false;
            if ((capture || engineering) && !ra2::factory::engineer_disk_state(capture)) return false;
            if (moving) {
                const auto base = ra2::factory::base();
                if (!base.mobile || base.deployed || !Session.Options.MCVRedeploy) return false;
                std::printf(" mobile %d %d short %d", base.x, base.y, int(Session.Options.ShortGame));
            }
            if (collect && !ra2::factory::crate_disk_state()) return false;
            if ((fleet || channel) && !ra2::factory::fleet_disk_state(channel)) return false;
            if (sailing && (Units.Count() != 4 || !Units[3]->IsSelected || Units[2]->Cargo.How_Many() != 1))
                return false;
            if (controls.custom_mission) {
                std::printf(" aircraft %d infantry %d structures %d", Aircraft.Count(), Infantry.Count(), Buildings.Count());
            } else if (guards) {
                // This save is taken just after deploying the yard. Enabling
                // aircraft in the rules does not put a plane on the map.
                std::printf(" guards %d infantry %d aircraft %d", Session.Options.UnitCount,
                            Infantry.Count(), Aircraft.Count());
                for (int i = 0; i < Infantry.Count(); ++i) {
                    const auto& man = *Infantry[i];
                    std::printf(" foot %d %d %d %d %d %d", man.PositionCoord.X, man.PositionCoord.Y,
                                man.PositionCoord.Z, man.Strength, int(man.Get_Mission()), int(man.Doing));
                }
            } else if (ra2::factory::flight()) {
                const AircraftClass* plane = nullptr;
                for (int i = 0; i < Aircraft.Count(); ++i)
                    if (Aircraft[i]->House == PlayerPtr && !Aircraft[i]->IsInLimbo) plane = Aircraft[i];
                if (!plane || !plane->In_Air() || !plane->IsSelected) return false;
                const auto& p = plane->PositionCoord;
                std::printf(" aircraft %d %d %d %d %d", p.X, p.Y, p.Z, plane->Ammo, int(plane->Get_Mission()));
            }
            if (controls.workshop) {
                const auto state = ra2::factory::state();
                std::printf(" credits %d progress %d", state.credits, state.offers[0].percent);
            }
            std::puts("");
            if (Frame < finish) return !controls.outcome;
            stage = read ? 5 : 6;
            return push_key(read ? SDL_SCANCODE_F9 : SDL_SCANCODE_F12);
        }
        case 5:
            ++stage;
            return controls.paused && Frame == 4 && push_key(SDL_SCANCODE_F12);
        case 7:
            // The old game can still advance and a second, valid slot can
            // still restore the earlier frame after rejecting a bad load.
            if (!GameActive || !ScenarioActive || !TacticalActive || controls.paused) return false;
            if (Frame < 12) return true;
            stage = missing_quick ? 6 : 5;
            return push_key(missing_quick ? SDL_SCANCODE_F12 : SDL_SCANCODE_F9);
        }
        return false;
    }
};

// A trigger first jumps to waypoint C, then scrolls to D. Observe the
// actual camera after each engine tick without steering it from the test.
struct MissionCameraExercise {
    Point2D last{0, 0};
    int steps = 0;
    bool at_start = false, arrived = false;

    bool input(bool done)
    {
        auto center = [](int index) {
            const Coord coord(Scen->Get_Waypoint_Cell(index)); // flat map, no bridges
            Point2D p = TacticalMap->Coord_To_Pixel_Absolute(coord);
            TacticalMap->Clamp_To_Tactical_Rect(p);
            return p;
        };
        const Point2D from = center(2), to = center(3), here = TacticalMap->Get_Tactical_Position();
        if (from.X >= to.X || from.Y != to.Y) return false;
        if (here != last) {
            if (!at_start && here == from) {
                if (!Frame) return false;
                at_start = true;
            } else if (at_start) {
                if (arrived || here.X <= last.X || here.X > to.X || here.Y != from.Y) return false;
                if (here == to) arrived = true;
                else ++steps;
            }
            last = here;
        }
        if (!done) return Frame < 300;
        if (!arrived || steps < 2) {
            std::fprintf(stderr, "ra2: mission view at %d,%d after %d intermediate positions\n",
                         here.X, here.Y, steps);
            return false;
        }
        std::printf("ra2: mission camera jump and scroll OK, %d intermediate positions\n", steps);
        return ra2::events::push_key(SDL_SCANCODE_F12);
    }
};

enum class Trial { solo, campaign, computer, field, production, base, base_field };
int play_local(bool self_test, Trial mode)
{
    const bool field = mode == Trial::field || mode == Trial::base_field;
    const bool skirmish = mode == Trial::computer || mode == Trial::field;
    const bool base_battle = mode == Trial::base || mode == Trial::base_field;
    const bool production = mode == Trial::production || base_battle;
    const auto* kind = std::getenv("RA2_TRIAL_KIND");
    const bool stages = mode == Trial::production && kind && !std::strcmp(kind, "campaign");
    const bool scenario = stages || (mode == Trial::production && kind && !std::strcmp(kind, "scenario"));
    const bool flight = production && ra2::factory::flight();
    const bool air_support = flight && base_battle;
    const bool air_test = air_support && (field ? std::getenv("RA2_TRIAL_ISLANDS") != nullptr :
                                                 !ra2::game::team_code());
    const bool naval = production && !base_battle && ra2::factory::naval();
    const bool coastal = self_test && field && Session.Options.MCVRedeploy && std::getenv("RA2_TEST_SHORE");
    const bool fleet_battle = base_battle && (!field || coastal) && ra2::factory::naval();
    const bool engineering = production && ra2::factory::engineers();
    const bool shields = production && ra2::factory::shield().enabled();
    const char* shield_mode = base_battle && shields ? std::getenv("RA2_TRIAL_SHIELD_AI") : nullptr;
    const bool shield_ai = shield_mode && !std::strcmp(shield_mode, "1");
    if (self_test && shield_ai) std::puts("ra2: computer building shields active");
    const bool test_shield_ai = self_test && base_battle && std::getenv("RA2_TEST_SHIELD_AI");
    if (test_shield_ai && (!shield_ai || Session.MaxPlayers != 2)) return 1;
    ra2::game::MenuText labels(ra2::game::MenuText::Source::trial);
    auto input = std::make_unique<Controls>();
    input->skirmish = skirmish;
    input->field = field;
    input->testing = self_test;
    if (mode == Trial::campaign || stages) input->campaign = std::make_unique<ra2::trial::Campaign>();
    if (stages) {
        const auto* count = std::getenv("RA2_TRIAL_CHAPTERS");
        if (!count || !input->campaign->attach(std::atoi(count))) return 1;
    }
    input->base_battle = base_battle;
    if (production) {
        using Panel = ra2::factory::Panel;
        input->workshop = std::make_unique<Panel>(base_battle ? Panel::Game::computer : Panel::Game::factory);
        input->ready = base_battle;
    }
    Exercise test;
    StoreExercise store{self_test ? std::getenv("RA2_TEST_TRIAL_STORE") : nullptr};
    const bool save_chapter = store.command && !std::strcmp(store.command, "campaign");
    if (save_chapter) store.command = nullptr;
    SkirmishExercise battle;
    FieldExercise map_test;
    ra2::factory::Exercise factory;
    ra2::factory::FlightExercise pilot;
    ra2::factory::NavalExercise captain;
    ra2::factory::EngineerExercise engineer_test;
    ra2::factory::SidebarExercise sidebar;
    ra2::factory::SentryExercise sentry;
    const bool sentry_test = self_test && mode == Trial::production && !scenario && !store.command &&
                             ra2::factory::defenses() && std::getenv("RA2_TEST_SENTRY");
    input->custom_mission = scenario;
    if (scenario) {
        input->transmission = std::make_unique<Controls::Transmission>();
        ra2::movie::transmission = &input->transmission->screen;
        ra2::movie::cutscene = [](int id) { Controls::active->movie(static_cast<VQType>(id), "Trigger"); };
    }
    input->test_paused_menu = self_test && scenario && std::getenv("RA2_TEST_PAUSED_MENU");
    input->engine_sidebar = production && std::getenv("RA2_TRIAL_SIDEBAR");
    ra2::game::TrialShortcuts keyboard(production, base_battle, std::min(10, ra2::factory::products()),
                                        shields, input->has_briefing());
    ra2::game::TrialSettings settings(self_test);
    input->minimap.sidebar(input->engine_sidebar);
    ra2::factory::ShieldExercise cover;
    ra2::factory::AIShieldExercise cpu_cover;
    ra2::factory::AirBattleExercise strike;
    ra2::factory::FleetExercise fleet;
    ra2::factory::BaseExercise base_test;
    ra2::factory::CrateExercise supplies;
    const bool collect = self_test && base_battle && !field && Session.MaxPlayers == 2 &&
                         Session.Options.Goodies && !Session.Options.UnitCount && !Rule->Shroud && !store.command;
    ra2::factory::BaseFieldExercise base_map_test;
    ra2::trial::CampaignExercise campaign_test;
    int stage = 0;
#ifdef RA2_TEST_SLOTS
    int slot_step = 0;
#endif
    int briefed = 0;
    MissionCameraExercise camera_test;
    bool placed_power = false;
    const char* capture = self_test && scenario ? std::getenv("RA2_TEST_SCREENSHOT") : nullptr;
    const bool capture_outcome = capture && !std::strcmp(capture, "outcome");
    const bool capture_movie = capture && !std::strncmp(capture, "movie-", 6);
    ra2::trial::TransmissionExercise transmission_test{capture_movie ? capture + 6 : ""};
    const bool capture_test = capture && !capture_outcome && !capture_movie;
    auto test_input = [&] {
        auto run = [&](auto& script, const auto&... args) {
            stage = script.stage;
            return script.input(args...);
        };
        if (capture_test) {
            using ra2::events::push_key;
            if (Frame < 12) return true;
            switch (stage++) {
            case 0: return push_key(SDL_SCANCODE_F11);
            case 1: return push_key(SDL_SCANCODE_SPACE);
            case 2: {
                using ra2::game::Shortcuts;
                Shortcuts::restore(Shortcuts::merge(Shortcuts::capture(), {{'I', "ScreenCapture"}}));
                return input->paused && push_key(SDL_SCANCODE_F11) && push_key(SDL_SCANCODE_I);
            }
            case 3: {
                using ra2::game::Shortcuts;
                using ra2::events::push_key_state;
                if (!input->paused || !input->note || ra2::window::game_key_held('I')) return false;
                input->note = nullptr;
                Shortcuts::restore(Shortcuts::merge(Shortcuts::capture(), {{'I' | KN_ALT_BIT, "ScreenCapture"}}));
                SDL_Event repeat{};
                repeat.type = SDL_EVENT_KEY_DOWN;
                repeat.key.scancode = SDL_SCANCODE_I;
                repeat.key.mod = SDL_KMOD_ALT;
                repeat.key.down = repeat.key.repeat = true;
                return push_key(SDL_SCANCODE_I) && push_key_state(SDL_SCANCODE_LALT, true, SDL_KMOD_ALT) &&
                       push_key_state(SDL_SCANCODE_I, true, SDL_KMOD_ALT) && SDL_PushEvent(&repeat) &&
                       push_key_state(SDL_SCANCODE_LALT, false) && push_key_state(SDL_SCANCODE_I, false);
            }
            case 4:
                return input->paused && input->note && !ra2::window::game_key_held('I') && push_key(SDL_SCANCODE_SPACE);
            case 5: return !input->paused && push_key(SDL_SCANCODE_F12);
            default: return false;
            }
        }
        auto press = [](const Rect& r) {
            return ra2::events::push_click(SDL_Point{TacticalRect.Width + r.X + r.Width / 2, r.Y + r.Height / 2});
        };
#ifdef RA2_TEST_SLOTS
        // Check the opening pause, then load the named save after winning chapter two.
        if (stages && save_chapter && std::getenv("RA2_TEST_SLOT_MENU") &&
            ((slot_step < 3 && Frame == 1) || slot_step == 6 ||
             (slot_step < 6 && input->outcome && input->campaign->number() == 2))) {
            using ra2::events::push_key;
            switch (slot_step++) {
            case 0: return push_key(SDL_SCANCODE_SPACE) && push_key(SDL_SCANCODE_F5);
            case 1: return input->paused && input->note && !std::strcmp(input->note, "WAIT TO SAVE") &&
                           push_key(SDL_SCANCODE_ESCAPE);
            case 2: return input->paused && push_key(SDL_SCANCODE_SPACE);
            case 3: return push_key(SDL_SCANCODE_F6);
            case 4:
                if (!input->note || std::strcmp(input->note, "MISSION OVER - NO SAVE")) return false;
                input->note = nullptr;
                return push_key(SDL_SCANCODE_F7);
            case 5: return input->note && !std::strcmp(input->note, "MISSION OVER - NO SAVE") &&
                           press(OptionsButtonRect);
            case 6: return Frame == 4 && input->paused && !input->outcome && input->note &&
                           !std::strcmp(input->note, "DISK LOAD OK") && push_key(SDL_SCANCODE_SPACE);
            }
        }
#endif
        if (input->test_paused_menu) {
            using ra2::events::push_key;
            if (!stage && Frame < 8) return true;
            if (stage == 1 && Frame < 12) return true;
            if (stage == 5 && Frame < 15) return true;
            switch (stage++) {
            case 0: return push_key(SDL_SCANCODE_F5);
            case 1: return input->saved == 8 && push_key(SDL_SCANCODE_F9);
            case 2: return input->paused && Frame == 8 && press(BriefingButtonRect);
            case 3: return Frame == 8 && input->paused_dialogs == 1 && press(OptionsButtonRect);
            case 4: return Frame == 8 && input->paused_dialogs == 2 && push_key(SDL_SCANCODE_SPACE);
            case 5: return push_key(SDL_SCANCODE_SPACE);
            case 6: return input->paused && push_key(SDL_SCANCODE_ESCAPE);
            default: return false;
            }
        }
        if (Frame == 3 && !base_battle && !input->recording.active() && !store.command && (input->campaign || input->engine_sidebar)) {
            const int chapter = input->campaign ? input->campaign->number() : 1;
            if (briefed != chapter) {
                briefed = chapter;
                return ra2::events::push_key(SDL_SCANCODE_F1);
            }
        }
        if (input->campaign && input->recording.active() && !input->recording.playback()) {
            if (const char* stop = std::getenv("RA2_TEST_RECORD_STOP")) {
                int chapter = 0, frame = 0;
                if (std::sscanf(stop, "%d/%d", &chapter, &frame) != 2) return false;
                if (chapter == input->campaign->number() && frame == Frame)
                    return ra2::events::push_key(SDL_SCANCODE_F12);
            }
        }
        if (mode == Trial::campaign && input->recording.active() && !input->recording.playback()) {
            using ra2::events::push_key;
            if (input->outcome) return push_key(input->campaign->next() ? SDL_SCANCODE_RETURN : SDL_SCANCODE_F12);
            if (Frame == 4) return Units.Count() && click(Units[0]->PositionCoord);
            if (Frame == 10)
                return Units.Count() && Units[0]->IsSelected && (input->campaign->number() == 1
                    ? click(Map[Cell(21, 17)].Center_Coord())
                    : Units.Count() == 2 && click(Units[1]->PositionCoord));
            return Frame < 600;
        }
        if (scenario && !input->recording.playback() && !store.command) {
            if (std::getenv("RA2_TEST_MISSION_CAMERA"))
                return camera_test.input(input->outcome != nullptr);
            if (stages && save_chapter && input->campaign->number() == 2 && Frame == 4) {
                using ra2::events::push_key;
                // Store a real second-level game before giving the next order.
                switch (stage++) {
                case 0: return push_key(SDL_SCANCODE_SPACE);
                case 1: return input->paused && push_key(std::getenv("RA2_TEST_SLOT") ? SDL_SCANCODE_F7 : SDL_SCANCODE_F6);
                case 2: return input->note && !std::strcmp(input->note,"DISK SAVE OK") && push_key(SDL_SCANCODE_R);
                case 3: return !input->paused && Scen->GlobalFlags[12].Value;
                default: return false;
                }
            }
            if (Frame == 4 && (flight || naval || engineering || shields)) {
                std::printf("ra2: mission forces, %d vehicles, %d infantry, %d aircraft, %d structures, shields %d\n",
                            Units.Count(), Infantry.Count(), Aircraft.Count(), Buildings.Count(), int(shields));
                if (naval && shields) {
                    const auto* wake = Rule->Wake;
                    const auto* pulse = Rule->ForceShieldInvokeAnim;
                    if (!wake || !pulse || std::strcmp(wake->Name(), "SWELL") ||
                        std::strcmp(pulse->Name(), "ARCFLASH") || !wake->ImageData || !pulse->ImageData)
                        return false;
                    std::puts("ra2: mission animations SWELL ARCFLASH");
                }
            }
            if (Frame == 24 && (Session.Messages.Num_Messages() || Scen->MissionTimer.Is_Active() || Teams.Count())) {
                auto text = [](const wchar_t* source) {
                    char utf8[512]{};
                    if (source) WideCharToMultiByte(CP_UTF8, 0, source, -1, utf8, sizeof(utf8), nullptr, nullptr);
                    return std::string(utf8);
                };
                std::printf("ra2: mission orders, %d vehicles, %d infantry, message [%s], timer [%s] %d\n",
                            Units.Count(), Infantry.Count(), text(Session.Messages.Get_Message(0)).c_str(),
                            text(Scen->MissionTimerTextCSF).c_str(), Scen->MissionTimer.Value());
            }
            if (const char* goal = std::getenv("RA2_TEST_TRAIN")) {
                using namespace ra2::factory;
                if (Frame == 5) {
                    if (!std::strcmp(goal, "Walker")) return ra2::events::push_key(SDL_SCANCODE_3);
                    if (!std::strcmp(goal, "Probe")) return ra2::events::push_key(SDL_SCANCODE_4);
                    if (!std::strcmp(goal, "Power")) return ra2::events::push_key(SDL_SCANCODE_6);
                    if (!std::strcmp(goal, "Kite")) return ra2::events::push_key(SDL_SCANCODE_9);
                    return false;
                }
                if (!placed_power && !std::strcmp(goal, "Power") && state().ready == Item::power) {
                    placed_power = true;
                    return place(15, 15, Item::power);
                }
            }
            if (std::getenv("RA2_TEST_RELIEF") &&
                !ra2::factory::relief(input->outcome != nullptr)) return false;
            if (std::getenv("RA2_TEST_RESTORE_POWER") &&
                !ra2::factory::restore_power(input->outcome != nullptr)) return false;
            // A draft need not have a reachable objective or even a vehicle.
            // Play the sample's opening orders if the corresponding units exist.
            if (capture_outcome && input->outcome && !stage++)
                return ra2::events::push_key(SDL_SCANCODE_F11);
            if (stages && input->outcome && input->campaign->next())
                return ra2::events::push_key(SDL_SCANCODE_RETURN);
            if (input->outcome || Frame >= 300) return ra2::events::push_key(SDL_SCANCODE_F12);
            if (const char* escort = std::getenv("RA2_TEST_ESCORT")) {
                // The first scout has its own arrival tag, not the convoy's victory tag.
                if (Frame == 5) return Units.Count() >= 2 && click(Units[0]->PositionCoord);
                if (Frame == 9) return click(Scen->Get_Waypoint_Coord(2));
                if (Frame == 130 && (!Scen->LocalFlags[10].Value || Scen->GlobalFlags[12].Value)) return false;
                if (!std::strcmp(escort, "timeout")) return true;
                if (Frame == 130) return Units.Count() >= 2 && click(Units[1]->PositionCoord);
                if (Frame == 134) return click(Scen->Get_Waypoint_Coord(3));
                return true;
            }
            if (Frame == 5 || Frame == 9) {
                for (int i = 0; i < Units.Count(); ++i) {
                    auto* u = Units[i];
                    if (!u->IsInLimbo && (u->House == PlayerPtr) == (Frame == 5)) {
                        click(u->PositionCoord);
                        break;
                    }
                }
            }
            return true;
        }
        if (sentry_test && !input->recording.playback())
            return run(sentry, input->paused, input->saved, input->engine_sidebar, input->recording.active());
        if (collect && !input->recording.playback()) return run(supplies, false, true);
        if (input->engine_sidebar && !base_battle && !flight && !naval && input->recording.active() && !input->recording.playback())
            return run(sidebar, input->recording.active());
        if (input->recording.active())
            return input->recording.exercise(input->paused, input->outcome, production, base_battle, skirmish, field);
        if (store.command) return run(store, *input);
        if (test_shield_ai) return !input->outcome && run(cpu_cover, input->paused, input->saved);
        if (fleet_battle) return !input->outcome && run(fleet, input->paused, input->saved, input->engine_sidebar, coastal);
        if (air_test) return run(strike, input->paused, input->saved, input->outcome);
        switch (mode) {
        case Trial::solo: return run(test, *input);
        case Trial::campaign: return run(campaign_test, *input->campaign, input->paused, input->outcome != nullptr);
        case Trial::computer: return run(battle, *input);
        case Trial::field: return run(map_test, *input);
        case Trial::production:
            if (input->engine_sidebar && !flight && !naval) return run(sidebar, input->recording.active());
            if (engineering) return run(engineer_test, input->paused, input->saved);
            if (shields) return run(cover, input->paused, input->saved);
            if (naval) return run(captain, input->paused, input->saved, input->engine_sidebar);
            if (flight) return run(pilot, input->paused, input->saved, input->engine_sidebar);
            return run(factory, input->paused, input->saved);
        case Trial::base: return run(base_test, input->paused, input->saved, input->outcome);
        case Trial::base_field: return run(base_map_test, input->paused, input->saved, input->outcome);
        }
        return false;
    };
    SetWindowTextA(MainWindow, scenario ? "Linux / Custom mission" : naval ? "Linux / Naval trial" :
                   air_support ? "Linux / Air support" : flight ? "Linux / Flight range" :
                   base_battle ? "Linux / Base battle" : production ? "Linux / Base production" :
                   skirmish ? "Linux / Scout skirmish" : input->campaign ? "Linux / Training campaign" :
                   "Linux / Scout trial");
    // A speed selected for this match survives a reload without changing
    // the next campaign or the main menu's default.
    int profile_speed = 0, match_speed = -1;
    auto restore_options = [&] {
        settings.restore();
        if (base_battle && ra2::trial::configured_battle()) {
            if (match_speed < 0) match_speed = ra2::trial::opening_speed();
            profile_speed = Options.GameSpeed;
            Options.GameSpeed = match_speed;
        }
        restore_tooltips();
        if (Session.Type != GAME_NORMAL) return true;
        // The saved world determines the difficulty of the next chapter,
        // even if a different profile is selected when it is resumed.
        Options.Difficulty = int(Scen->Difficulty);
        if (self_test)
            std::printf("ra2: mission difficulty %d vs %d\n", int(Scen->Difficulty), int(Scen->CDifficulty));
        return Options.Difficulty >= 0 && Options.Difficulty <= 2;
    };
    auto start = [&](const char* file) {
        if (input->transmission && Has_Ingame_Movies()) Stop_Ingame_Movie();
        if (input->results.available()) {
            ra2::window::set_panel(input->panel.data(), width, input->height);
            input->results = {};
        }
        const bool from_save = file != nullptr;
        SpecialDialog = SDLG_NONE;
        if (production) {
            input->workshop->reset();
            if (stages) {
                if (!ra2::factory::Mission::reset(false,file,input->campaign.get())) return false;
            } else if (!(base_battle ? reset_base_mission(file) : reset_production_mission(file))) return false;
        } else if (skirmish) {
            if (!reset_skirmish_mission(file)) return false;
        } else {
            if (Session.Is_In_Game()) Session.Pause();
            ScenarioActive = TacticalActive = false;
            PlayerWins = PlayerLoses = PlayerRestarts = PlayerAborts = false;
            GameActive = true;
            if (input->campaign) {
                if (!input->campaign->load(file)) return false;
            } else if (from_save ? !Load_Game(file) : !Read_Scenario("MISSION.MAP")) return false;
            TacticalActive = ScenarioActive = true;
            Session.Resume();
        }
        if (!restore_options()) return false;
        input->ready = !from_save && mode != Trial::production;
        input->paused = from_save;
        input->enemy_view = input->move_camera = false;
        input->camera_slot = 0;
        input->pan_x = input->pan_y = 0;
        input->follow_recording = false;
        input->minimap.reset();
        input->outcome = input->note = nullptr;
        return !from_save || refresh_map(self_test);
    };
    if (skirmish || production) {
        if (!restore_options()) return 1;
    } else if (!start(nullptr)) return 1;
    if (const char* resume = std::getenv("RA2_TRIAL_RESUME"); resume && !std::strcmp(resume, "1")) {
        ra2::trial::SlotChoice slot;
        if (const char* name = std::getenv("RA2_TRIAL_RESUME_NAME")) slot.name = name;
        if (const char* error = disk_error(false, slot.name.empty() ? nullptr : &slot)) {
            std::fprintf(stderr, "ra2: cannot resume: %s\n", error);
            return 2;
        }
        if (!start(disk)) return 1;
        // The original save stores the actual stage, including branches.
        // Check later chapters first, before warning about skipped openings.
        bool missing_intro = false;
        if (scenario) {
            const int current = stages ? input->campaign->number() : 1;
            for (int i = stages ? input->campaign->total() : 1; i > 0; --i) {
                char key[48];
                std::snprintf(key, sizeof(key), "RA2_TRIAL_MISSING_INTRO_%d", i);
                const char* name = std::getenv(key);
                if (!name) continue;
                if (i > current) {
                    std::fprintf(stderr, "ra2: mission %d: Basic/Intro (%s): file not found\n", i, name);
                    return 2;
                }
                std::fprintf(stderr, "ra2: mission %d: missing Intro (%s), resuming without it\n", i, name);
                missing_intro = true;
            }
        }
        if (self_test) {
            std::printf("ra2: resumed save at frame %d, paused %d, units %d\n", Frame, int(input->paused), Units.Count());
            return input->paused && Frame >= 4 && MainWindow && GameActive ? 0 : 1;
        }
        input->flash(missing_intro ? "INTRO MISSING" : "DISK LOAD OK");
    }
    auto& recording = input->recording;
    // A branch can skip maps. Replay parts follow play order, independent of map numbers.
    int part = 1;
    if (!recording.start(self_test)) {
        std::fputs("ra2: could not open the trial recording stream\n", stderr);
        return 1;
    }
    if (recording.playback()) input->ready = false;
    else if (scenario && !input->paused) input->movie(Scen->IntroMovie, "Intro");
    ra2::trial::Music music(std::getenv("RA2_TRIAL_SCORE_ACTION") != nullptr);
    ra2::trial::PauseAudio feedback;
    input->update_keys();
    auto deadline = SDL_GetTicks() + (stages ? 185000 : field || base_battle ? 135000 : production ? 95000 : 45000);
    const bool test_skirmish = self_test && base_battle && ra2::trial::configured_battle();
    if (test_skirmish) std::printf("ra2: skirmish opening speed %d\n", int(Options.GameSpeed));
    while (MainWindow) {
        if (input->campaign) music.chapter(input->campaign->number());
#ifdef RA2_TEST_MINIMAP
        if (self_test && Frame == 4 && std::getenv("RA2_TEST_MINIMAP"))
            return input->minimap.exercise({input->panel.data(), width, width, input->height},
                [] { return Controls::active->camera() && Controls::active->draw(); }) ? 0 : 1;
#endif
        if (capture_movie && !transmission_test.input(input->on_air(), input->paused, input->saved)) return 1;
        if (recording.continuing()) {
            if (!input->campaign || !input->outcome || !input->campaign->next()) {
                std::fputs("ra2: replay chapter ended before a campaign victory\n", stderr);
                return 1;
            }
            input->action = Action::advance;
        } else if (self_test && SDL_GetTicks() > deadline) {
            std::fprintf(stderr, "ra2: controls timed out at step %d, frame %d\n", stage, Frame);
            return 1;
        } else if (self_test && !Scen->HoldCount && !test_input()) {
            std::fprintf(stderr, "ra2: controls failed at step %d, frame %d\n", stage, Frame);
            return 1;
        }
        Windows_Message_Handler();
        if (!MainWindow || input->action == Action::quit) break;
        if (SpecialDialog != SDLG_NONE && SpecialDialog != briefing_dialog && recording.active()) {
            SpecialDialog = SDLG_NONE;
            input->flash("NO LOAD OR RESTART");
        }
        if (SpecialDialog != SDLG_NONE) {
            if (!input->menu(self_test)) return 1;
            if (!recording.active()) {
                if (match_speed >= 0) {
                    match_speed = Options.GameSpeed;
                    Options.GameSpeed = profile_speed;
                }
                settings.after_menu();
                if (match_speed >= 0) Options.GameSpeed = match_speed;
            }
            if (input->pending_exit()) break;
            input->update_keys();
        }
        if (!MainWindow || input->closing) break;
        const Action action = input->action;
        input->action = Action::none;
        if (recording.active() && PlayerRestarts) return 1;
        if (action == Action::advance && input->campaign) {
            // Wait for a validated victory before reading the next stream.
            // Scenario loading itself runs outside Record / Play mode.
            if (!recording.finish() || !input->campaign->advance() || !start(nullptr) ||
                !recording.start(self_test, ++part)) return 1;
            if (recording.playback()) input->ready = false;
            else if (scenario) input->movie(Scen->IntroMovie, "Intro");
            // Handle any close request from the map load before the first tick.
            continue;
        } else if (action == Action::restart || PlayerRestarts) {
            if (!start(nullptr)) return 1;
            if (scenario) input->movie(Scen->IntroMovie, "Intro");
        } else if (action == Action::skip_movie) {
            if (input->on_air()) Stop_Ingame_Movie();
            input->idle_refresh = 0;
        } else if (action == Action::pause && !input->outcome) {
            input->paused = !input->ready && !input->paused;
            input->ready = false;
        } else if (action == Action::delete_named || action == Action::load_disk || action == Action::load_named ||
                   ((action == Action::save_disk || action == Action::save_named) && input->can_save())) {
            const bool writing = action == Action::save_disk || action == Action::save_named;
            const bool deleting = action == Action::delete_named;
            const bool named = deleting || action == Action::save_named || action == Action::load_named;
            ra2::trial::SlotChoice slot;
            wchar_t description[25] = L"Linux trial";
            if (named) {
                music.update(true);
                feedback.update(true);
                const SlotMode mode = writing ? SlotMode::save : deleting ? SlotMode::erase : SlotMode::load;
                if (!input->menu(self_test, &slot, mode)) return 1;
                if (input->closing || !MainWindow) break;
                if (slot.error) input->flash(slot.error);
                if (slot.name.empty()) continue;
                if (deleting) {
                    input->flash(ra2::trial::store_command("delete", slot.key()) ? "DELETE FAILED" : "SAVE DELETED");
                    continue;
                }
                if (writing && !MultiByteToWideChar(CP_UTF8, 0, slot.name.c_str(), -1, description, 25)) {
                    input->flash("INVALID SAVE NAME");
                    continue;
                }
            }
            if (writing && !Save_Game(disk, description, false)) input->flash("SAVE FAILED");
            else if (const char* error = disk_error(writing, named ? &slot : nullptr)) input->flash(error);
            else {
                if (!writing && !start(disk)) return 1;
                input->flash(writing ? "DISK SAVE OK" : "DISK LOAD OK");
            }
        } else if (action == Action::save && input->can_save()) {
            if (!Save_Game(quick, production ? L"Production quick save" : L"Scout quick save", false)) {
                input->flash("SAVE FAILED");
            } else {
                input->saved = Frame;
                input->flash("QUICK SAVE OK");
            }
        } else if (action == Action::load) {
            if (input->saved < 0) input->flash("NO QUICK SAVE");
            else if (!Can_Load_Game(quick, Session.Type)) input->flash("INCOMPATIBLE SAVE");
            else {
                if (!start(quick) || Frame != input->saved) return 1;
                input->flash("QUICK LOAD OK");
            }
        }
        if (!MainWindow) break;
        if (!input->camera()) return 1;
        const auto tick_start = SDL_GetTicksNS();
        if (action == Action::step) input->paused = true;
        const bool idle = recording.complete() || (input->paused && action != Action::step) || input->outcome ||
                          (input->ready && Frame >= 4) || !GameInFocus;
        // SDL retains the last frame. When nothing changes, poll input and
        // audio without uploading a full-screen software texture 60 times/s.
        const auto now = SDL_GetTicks();
        if (!idle || now >= input->idle_refresh) {
            if (!input->draw(!idle)) return 1;
            input->idle_refresh = idle ? now + 500 : 0;
            if (input->note && input->expires > now)
                input->idle_refresh = std::min(input->idle_refresh, input->expires);
        }
        if (input->on_air()) Pause_Ingame_Movie(idle);
        feedback.update(input->paused);
        music.update(idle || input->paused || input->ready);
        if (idle) {
            Sleep(16);
            continue;
        }
        if (production) {
            const auto frame = int(Frame);
            const bool held = Scen->HoldCount != 0;
            TrialSkirmishTest = test_skirmish;
            if (shield_ai && !held) ra2::factory::choose_shield_targets();
            const bool running = ra2::factory::step();
            TrialSkirmishTest = false;
            // While action 117 holds the mission, Main_Loop renders more
            // movie frames but writes no simulation tick to the recording.
            if (held && Frame == frame) {
                if (self_test) SDL_Delay(4);
            } else if (!recording.after_step()) return 1;
            if (self_test && !held && input->on_air()) SDL_Delay(9);
            if (!input->pace(tick_start)) return 1;
            if (running || PlayerRestarts) continue;
            if (PlayerAborts || (!PlayerWins && !PlayerLoses)) break;
            if (scenario) {
                input->note = nullptr;
                input->outcome = !PlayerWins ? "MISSION FAILED" : !stages ? "MISSION COMPLETE" :
                                 input->campaign->next() ? "ENTER NEXT MISSION" : "CAMPAIGN COMPLETE";
                if (Has_Ingame_Movies()) ra2::movie::finish_transmissions();
                input->movie(PlayerWins ? Scen->WinMovie : Scen->LoseMovie, PlayerWins ? "Win" : "Lose");
                std::printf("ra2: scenario %s at frame %d, flags %d %d\n", input->outcome, Frame,
                            int(Scen->LocalFlags[10].Value), int(Scen->GlobalFlags[12].Value));
                continue;
            }
            if (!base_battle) break;
            input->note = nullptr;
            input->outcome = PlayerWins && PlayerLoses ? "DRAW" : PlayerWins ? "TRIAL WON" : "TRIAL LOST";
            if (!input->show_results()) return 1;
            std::printf("ra2: base battle %d, %s, buildings %d vs %d\n", Frame, input->outcome,
                        ra2::factory::base().buildings, ra2::factory::base(true).buildings);
        } else if (skirmish) {
            using Status = LanMissionStatus;
            const auto state = step_lan_mission();
            if (!recording.after_step()) return 1;
            if (!input->pace(tick_start)) return 1;
            if (state == Status::left) break;
            if (state == Status::playing || PlayerRestarts) continue;
            if (state != Status::won && state != Status::lost && state != Status::draw) return 1;
            input->outcome = state == Status::draw ? "DRAW" : state == Status::won ? "TRIAL WON" : "TRIAL LOST";
            if (!input->show_results()) return 1;
            std::printf("ra2: scout skirmish %d, %s, %d remaining, %d HP\n", Frame, input->outcome,
                        Units.Count(), Units.Count() ? Units[0]->Strength : 0);
        } else {
            const bool stopped = Main_Loop();
            if (!recording.after_step()) return 1;
            if (!input->pace(tick_start)) return 1;
            if (stopped && !PlayerRestarts) {
                if (!input->campaign || PlayerAborts || (!PlayerWins && !PlayerLoses)) break;
                input->outcome = PlayerWins ? "MISSION COMPLETE" : "MISSION FAILED";
                input->note = nullptr;
                std::printf("ra2: campaign %d, %s at frame %d\n", input->campaign->number(),
                            input->outcome,Frame);
            }
        }
    }
    if (sentry_test && !recording.playback() && !sentry.complete()) return 1;
    if (recording.active()) return recording.finish() ? 0 : 1;
    if (capture_test) return stage == 6 ? 0 : 1;
    if (input->test_paused_menu) {
        if (stage != 7 || input->paused_dialogs != 3 || Frame != 15 || !input->pending_exit()) return 1;
        std::puts("ra2: paused sidebar, briefing, options, resume and exit OK");
    } else if (store.command) {
        if (store.stage != 6) return 1;
        std::printf("ra2: disk test %s OK\n", store.command);
    } else if (self_test && mode == Trial::campaign) {
        if (!campaign_test.complete()) return 1;
        std::puts("ra2: campaign timeout, restart, cell triggers, advance, relay, load and win OK");
    } else if (test_shield_ai) {
        if (!cpu_cover.complete()) return 1;
        std::puts("ra2: AI shield, blocked hit, blackout, quick load and power recovery OK");
    } else if (collect) {
        if (supplies.stage != 3) return 1;
        std::puts("ra2: crate collection and replacement OK");
    } else if (self_test && fleet_battle) {
        if (!fleet.complete()) return 1;
        std::puts("ra2: naval base, shipyard, sailing, in-motion load, hovercraft and restart OK");
    } else if (self_test && air_test) {
        if (!strike.complete()) return 1;
        std::puts("ra2: air support, mining, selection, in-flight load, player and AI attacks, restart OK");
    } else if (self_test && mode == Trial::base_field) {
        if (!base_map_test.complete()) return 1;
        std::puts("ra2: base field, deployment, refinery, save, load, mining and AI attack OK");
    } else if (self_test && base_battle) {
        if (!base_test.complete()) return 1;
        if (Session.Options.MCVRedeploy && Session.MaxPlayers == 2)
            std::puts("ra2: deploy, relocate and redeploy a construction yard OK");
        else std::puts("ra2: deploy, build, train, save, switch bases, attack, win and restart OK");
    } else if (self_test && scenario) {
        if (!input->outcome && Frame < 300) return 1;
        if (stages)
            std::printf("ra2: reached mission %d of %d\n", input->campaign->number(), input->campaign->total());
        std::puts("ra2: scenario test OK");
    } else if (sentry_test) {
        std::puts("ra2: sentry and power plant, separate queues, hold, cancel, load and placement OK");
    } else if (self_test && input->engine_sidebar && !flight && !naval) {
        if (!sidebar.complete()) return 1;
        std::puts("ra2: engine sidebar, placement cursor, tab switching and concurrent production OK");
    } else if (self_test && engineering) {
        if (!engineer_test.complete()) return 1;
        std::puts("ra2: engineers, shared queue, repair, enemy and neutral capture, vehicle, load and restart OK");
    } else if (self_test && shields) {
        if (!cover.complete()) return 1;
        std::puts("ra2: shield charge, targeting, cancellation, blackout, protection, load and restart OK");
    } else if (self_test && naval) {
        if (!captain.complete()) return 1;
        std::puts("ra2: shipyard, patrol, sailing, combat, hovercraft, boarding, save, load, landing and restart OK");
    } else if (self_test && flight) {
        if (!pilot.complete()) return 1;
        std::puts("ra2: flight range takeoff, landing, pad, production, attack, save, load and restart OK");
    } else if (self_test && production) {
        if (factory.stage != 18) return 1;
        std::puts("ra2: production orders, hold, resume, placement, training, harvesting, save, restart, rally, repair and sale OK");
    } else if (self_test && field) {
        if (map_test.stage != 10) return 1;
        std::puts("ra2: scout map, camera, orders, save, load and result OK");
    } else if (self_test && skirmish) {
        if (battle.stage != 13 || input->menus != 1) return 1;
        std::puts("ra2: skirmish, attacks, pause, save, load, menu, win, restart and defeat OK");
    } else if (self_test) {
        if (test.stage != 17 || input->menus != 2) return 1;
        std::puts("ra2: Scout trial controls, teams, pause, quick load, delete, disc cancellation, restart and quit OK");
    }
    return 0;
}
} // namespace

int play_test_mission(bool self_test, bool campaign)
{
    ra2::game::prepare_mission_difficulty(self_test);
    return play_local(self_test, campaign ? Trial::campaign : Trial::solo);
}

int play_skirmish_trial(bool self_test, bool field)
{
    if (field && self_test) return run_skirmish_mission([] { return play_local(true, Trial::field); });
    if (field) return run_skirmish_mission([] { return play_local(false, Trial::field); });
    if (self_test) return run_skirmish_mission([] { return play_local(true, Trial::computer); });
    return run_skirmish_mission([] { return play_local(false, Trial::computer); });
}

int play_factory_trial(bool self_test)
{
    ra2::game::prepare_mission_difficulty(self_test);
    if (self_test) return run_production_mission([] { return play_local(true, Trial::production); });
    return run_production_mission([] { return play_local(false, Trial::production); });
}

int play_base_battle(bool self_test, bool field)
{
    if (field && self_test) return run_base_mission([] { return play_local(true, Trial::base_field); });
    if (field) return run_base_mission([] { return play_local(false, Trial::base_field); });
    if (self_test) return run_base_mission([] { return play_local(true, Trial::base); });
    return run_base_mission([] { return play_local(false, Trial::base); });
}

namespace {
const char* result_label(LanMissionStatus status)
{
    switch (status) {
    case LanMissionStatus::won: return "TRIAL WON";
    case LanMissionStatus::lost: return "TRIAL LOST";
    case LanMissionStatus::draw: return "DRAW";
    default: return nullptr;
    }
}

// All seats run in this process using the recorded engine command queue.
// No lobby or peer can advance playback while the viewer has it paused.
int watch_network(Controls& controls, ra2::trial::Music& music)
{
    auto& recording = controls.recording;
    SetWindowTextA(MainWindow, ra2::i18n::translate("Multiplayer replay"));
    while (MainWindow) {
        const auto tick_start = SDL_GetTicksNS();
        if (controls.testing && !recording.exercise(controls.paused, false, controls.base_battle,
                                                   controls.base_battle, false, controls.field)) return 1;
        Windows_Message_Handler();
        if (!MainWindow || controls.action == Action::quit) break;
        if (controls.action == Action::pause && !recording.complete()) {
            controls.paused = !controls.paused;
            controls.idle_refresh = 0;
        }
        const bool step = controls.action == Action::step;
        if (step) controls.paused = true;
        controls.action = Action::none;
        if (!controls.camera()) return 1;
        const bool idle = (controls.paused && !step) || recording.complete() || !GameInFocus;
        music.update(idle || controls.paused);
        const auto now = SDL_GetTicks();
        if (!idle || now >= controls.idle_refresh) {
            if (!controls.draw(!idle)) return 1;
            controls.idle_refresh = idle ? now + 500 : 0;
        }
        if (idle) {
            SDL_Delay(16);
            continue;
        }
        const bool stopped = Main_Loop();
        if (!recording.after_step() || (stopped && !recording.complete())) return 1;
        if (recording.complete()) {
            controls.outcome = result_label(lan_mission_outcome());
            // An early exit can leave a valid recording without a score.
            if (controls.outcome && !controls.show_results()) return 1;
        }
        if (!controls.pace(tick_start)) return 1;
    }
    return recording.finish() ? 0 : 1;
}

int play_network(bool host)
{
    using Status = LanMissionStatus;
    auto& controls = *Controls::active;
    controls.ready = false;
    const bool bases = controls.base_battle;
    ra2::game::TrialShortcuts keys(bases, bases, bases ? std::min(10, ra2::factory::products()) : 0,
                                   bases && ra2::factory::shield().enabled());
    auto& recording = controls.recording;
    if (!recording.start(controls.testing)) return 1;
    // The local replay viewer does not run the live LAN input handlers.
    if (!recording.playback()) keys.use_network_keys(ra2::game::LanDiplomacy::enabled());
    if (!controls.testing) ra2::game::load_network_settings();
    restore_tooltips();
    controls.update_keys();
    const bool again = ra2::game::LanLobby::get()->test("save-again");
    const bool test_save_exit = ra2::game::LanLobby::get()->test("save-exit");
    const bool test_save = again || test_save_exit || ra2::game::LanLobby::get()->test("save");
    const bool test_speed = ra2::game::LanLobby::get()->test("speed");
    const bool test_music = ra2::game::LanLobby::get()->test("music");
    if (test_music) Options.InGameMusic = true;
    ra2::trial::Music music;
    if (bases) {
        using Panel = ra2::factory::Panel;
        controls.workshop = std::make_unique<Panel>(host ? Panel::Game::host : Panel::Game::guest);
        controls.engine_sidebar = std::getenv("RA2_TRIAL_SIDEBAR") != nullptr;
        controls.minimap.sidebar(controls.engine_sidebar);
    }
    const auto seats = ra2::game::LanLobby::get()->seats;
    SetWindowTextA(MainWindow, seats.total() > 2 ? ra2::i18n::translate(seats.label()) :
                                     bases ? host ? "Base LAN / Red" : "Base LAN / Blue" :
                                     host ? "Scout LAN / Red" : "Scout LAN / Blue");
    ra2::window::set_panel(controls.panel.data(), width, controls.height);
    if (recording.playback()) return watch_network(controls, music);
    controls.chat = std::make_unique<ra2::game::LanChat>(&ra2::game::LanLobby::get()->display_names);
#ifdef RA2_TEST_CHAT
    if (controls.testing && !controls.chat->check_names()) return 1;
#endif
    auto status = Status::playing;
    const int local = seats.local;
    bool attacked = false;
    ra2::factory::LanExercise base_test;
    // All-human matches send their exit and sale orders earlier than
    // games with computer opponents. Save after recruiting, before either.
    const bool group = seats.count > 2 && !seats.computers;
    const int save_at = !bases ? (again ? 172 : 35) : group ? (seats.count == 4 ? 190 : 230) : 325;
    if (test_save && Frame && bases) {
        if (Options.GameSpeed != 3) return 1;
        base_test.stage = 4;
    }
    ra2::factory::CrateExercise supplies;
    const bool collect = bases && !controls.field && seats.total() == 2 && Session.Options.Goodies && !Rule->Shroud;
    bool exit_requested = false;
    // Only the host opens the map in scripted matches. Camera and HUD
    // changes must never affect the shared game state.
    if (controls.testing && host && !ra2::events::push_key(SDL_SCANCODE_M)) return 1;
    while (status == Status::playing) {
        const auto tick_start = SDL_GetTicksNS();
        if (test_save && bases && host && Frame == 100 && !ra2::events::push_key(SDL_SCANCODE_EQUALS)) return 1;
        // Save between production clicks. The scripted player must not issue
        // an extra order during the confirmation interval after a reload.
        if (test_save && host && Frame == save_at && !ra2::events::push_key(SDL_SCANCODE_F6)) return 1;
        if (test_speed && !controls.lan_speed.exercise(host)) {
            std::fprintf(stderr, "ra2: LAN speed %d at frame %d\n", Options.GameSpeed, Frame);
            return 1;
        }
        if (controls.testing && bases) {
            const bool waiting = test_save && Frame >= save_at && Frame < save_at + 75;
            if (!waiting && (collect ? !supplies.input(true, host) : !base_test.input(host, controls.field))) {
                std::fprintf(stderr, "ra2: LAN production failed at stage %d, frame %d\n", base_test.stage, Frame);
                return 1;
            }
        } else if (controls.testing && controls.field) {
            if (Frame >= 6000 || (Frame <= 24 && Units.Count() != 2)) return 1;
            if (Frame == 4 && !click(Units[local]->PositionCoord)) return 1;
            if (Frame == 9 && (!Units[local]->IsSelected || !ra2::events::push_key(SDL_SCANCODE_END))) return 1;
            if (Frame == 14 && !click(Units[1-local]->PositionCoord)) return 1;
            if (Frame == 20 && !ra2::events::push_key(SDL_SCANCODE_HOME)) return 1;
        } else if (controls.testing) {
            if (Frame >= 600 || (Frame <= 140 && Units.Count() != 2)) return 1;
            if (Frame == 4 && !click(Units[local]->PositionCoord)) return 1;
            if (Frame == (host ? 8 : 24) && (!Units[local]->IsSelected ||
                    !click((host ? Cell(16, 18) : Cell(25, 21)).As_Coord()))) return 1;
            if (Frame == 140 && !click(Units[1-local]->PositionCoord)) return 1;
        }
        if (controls.testing && !host && Frame == 40 && ra2::game::LanLobby::get()->test("leave") &&
            !ra2::events::push_key(SDL_SCANCODE_F12)) return 1;
        auto* save = ra2::game::LanSave::current();
        if (test_save_exit && !host && !exit_requested && save && save->verifying()) {
            std::printf("ra2: leaving during save verification at frame %d\n", Frame);
            if (!ra2::events::push_key(SDL_SCANCODE_F12)) return 1;
        }
        // Network frames must advance even if the other window has focus.
        Windows_Message_Handler();
        if (save) if (const auto* note = save->message()) controls.flash(note);
        if (const auto* note = controls.lan_speed.update()) controls.flash(note);
        if (MainWindow && (!controls.chat->update(controls.testing && !test_save, host) || !controls.camera())) return 1;
        // The original LAN loop skips the map in background windows. Keep
        // accepting messages and orders, but limit the matching panel too.
        const bool background = !controls.testing && !GameInFocus;
        const auto now = SDL_GetTicks();
        if (MainWindow && (!background || now >= controls.idle_refresh)) {
            if (!controls.draw(true)) return 1;
            controls.idle_refresh = background ? now + 500 : 0;
        }
        if (controls.testing && controls.minimap.visible() != host) return 1;
        music.update(!controls.testing && !GameInFocus);
        if (test_music && Frame == 35) {
            if (!music.playing()) return 1;
            std::puts("ra2: local music during LAN match OK");
        }
        // Leaving can consume multiple ticks while the engine waits for
        // acknowledgements. End the recording before that transport drain.
        // Finish the shared save first. Its last confirmation must run on
        // every peer before a local EXIT can advance several frames at once.
        exit_requested |= controls.action == Action::quit;
        const bool leaving = !MainWindow || (exit_requested && (!save || !save->busy()));
        if (leaving && !recording.finish()) return 1;
        status = step_lan_mission(leaving);
        if (save && status == Status::playing) save->after_frame();
        if (recording.active() && status != Status::error && status != Status::timeout &&
            status != Status::peer_left && !recording.after_step()) return 1;
        if (test_save && status == Status::playing) {
            auto random = Scen->RandomNumber;
            std::printf("save-tick %d %d %d %d %d", Frame, int(random()), int(Options.GameSpeed),
                        PlayerPtr->HeapID, CurrentObject.Count());
            for (int i = 0; i < Units.Count(); ++i) {
                const auto* u = Units[i];
                std::printf(" %d %d %d %d %d", u->House->HeapID, u->PositionCoord.X, u->PositionCoord.Y,
                            u->Strength, int(u->Get_Mission()));
            }
            std::puts("");
            std::fflush(stdout);
        }
        if (controls.testing && bases) {
            if (seats.total() == 2 || status == Status::playing) base_test.trace(host);
        } else if (controls.testing && Units.Count() == 2 && Units[local]->Get_Mission() == MISSION_ATTACK &&
            Units[local]->TarCom == Units[1 - local]) attacked = true;
        if (!controls.pace(tick_start)) return 1;
    }
    controls.chat.reset();
    music.update(true);
    if (!recording.finish()) return 1;
    switch (status) {
    case Status::won:
    case Status::lost:
    case Status::draw:
        controls.outcome = result_label(status);
        break;
    case Status::peer_left: return int(ra2::game::LanNotice::left);
    case Status::timeout: return int(ra2::game::LanNotice::disconnected);
    case Status::left:
        if (!controls.testing || test_save_exit || ra2::game::LanLobby::get()->test("leave")) return 0;
        if (seats.count != 4 || !host || Frame < 320) return 1;
        std::puts("ra2: host surrendered");
        return 0;
    default: std::fputs("ra2: LAN mission stopped with an error\n", stderr); return 1;
    }
    controls.note = nullptr;
    if (!controls.show_results()) return 1;
    if (seats.total() > 2) {
        std::printf("ra2: base LAN %d, %s, %s\n", Frame, seats.name(local), controls.outcome);
    } else if (bases) {
        std::printf("ra2: base LAN %d, %s, buildings %d vs %d\n", Frame, controls.outcome,
                    ra2::factory::base(!host).buildings, ra2::factory::base(host).buildings);
    } else {
        std::printf("ra2: scout LAN %d, %s, %d remaining, %d HP\n", Frame, controls.outcome,
                    Units.Count(), Units.Count() ? Units[0]->Strength : 0);
    }
    if (controls.testing && bases) {
        // A scripted surrender decides the human-only fixtures. An AI can
        // actually beat the attacking team, so check the engine's final tally.
        const bool winner = seats.computers ? Session.Score[local].Wins != 0 :
                            seats.total() > 2 ? ra2::game::teamed(ra2::game::team_code(), local, seats.count - 1) : host;
        if ((collect ? supplies.stage != 3 : base_test.stage != 5) || status != (winner ? Status::won : Status::lost) ||
            !controls.draw() || !ra2::events::push_key(SDL_SCANCODE_ESCAPE)) return 1;
    } else if (controls.testing) {
        if (!attacked || !controls.draw()) return 1;
        if (status == Status::draw) {
            if (Units.Count()) return 1;
        } else if (Units.Count() != 1 || (status != Status::won && status != Status::lost) ||
                   (status == Status::won) != (Units[0]->House == PlayerPtr)) return 1;
        if (!ra2::events::push_key(SDL_SCANCODE_ESCAPE)) return 1;
    }
    while (MainWindow && controls.action != Action::quit) {
        Windows_Message_Handler();
        const auto now = SDL_GetTicks();
        if (MainWindow && now >= controls.idle_refresh) {
            if (!controls.camera() || !controls.draw()) return 1;
            controls.idle_refresh = now + 500;
        }
        SDL_Delay(16);
    }
    return 0;
}
} // namespace

int play_lan_trial(bool host, unsigned port, bool self_test, bool field, bool bases)
{
    ra2::game::MenuText labels(ra2::game::MenuText::Source::trial);
    auto controls = std::make_unique<Controls>();
    controls->network = true;
    controls->base_battle = bases;
    controls->field = field;
    controls->host = host;
    controls->testing = self_test;
    ra2::game::LanLobby lobby(host, port, bases, self_test);
    const int result = run_lan_mission(host, port, play_network, bases);
    // The replay menu reports playback failures. No peer is involved.
    const char* mode = std::getenv("RA2_TRIAL_RECORD");
    return mode && !std::strcmp(mode, "play") ? result : lobby.finish(result);
}
