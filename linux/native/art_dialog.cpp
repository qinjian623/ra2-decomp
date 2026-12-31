// SPDX-License-Identifier: GPL-3.0-or-later
#include "art_dialog.h"
#include "art_profile.h"
#include "art_roles.h"
#include "unit_art_catalog.h"
#include "image_view.h"
#include "voxel_view.h"
#include "screen.h"
#include "ccini.h"
#include "input_events.h"
#include "msgloop.h"
#include "windlg.h"
#include "../font/localization.h"
#include <algorithm>
#include <cstdio>
#include <strings.h>

namespace OwnerDraw {
HWND Begin_Dialog(int, DLGPROC, int);
void End_Dialog(HWND);
int Default_Dialog_Proc(HWND, UINT, WPARAM, LPARAM);
void Display_Dialog(HWND);
}

namespace ra2::game {
namespace {
using namespace pixels;
constexpr int units = 1860, assign = 1861, back = 1670, title = 1036, hint = 1685;
constexpr int graphics = 17268, preview = 17269, builtin = 17270, apply = 17271;
constexpr int item_text = 17272, subtitle = 17273, fill_unset = 17274;
constexpr const char* no_art = "No matching local graphics in this folder.";

struct Row {
    const ArtRole* role;
    std::vector<const UnitArtChoice*> choices;
    int selected = 0, suggestion = -1;
};

struct Draft {
    CCINIClass ini;
    std::vector<Row> rows;
    int unit = 0;
    bool changed = false;

    void populate(const std::vector<UnitArtChoice>& all)
    {
        for (const auto& role : art_roles) {
            Row row{&role};
            const auto current = art_choice(ini,role);
            for (const auto& art : all) {
                if (std::find(art.roles.begin(),art.roles.end(),role.name) == art.roles.end()) continue;
                if (!strcasecmp(art.type.c_str(),current.c_str())) row.selected = int(row.choices.size());
                // Keep explicit image, icon and shadow choices, even when
                // their files are unavailable in the current directory.
                if (art.recommended == role.name && current.empty() &&
                    !ini.Is_Present("BuildingShadows",role.name) &&
                    !ini.Is_Present("InfantryShadows",role.name))
                    row.selected = row.suggestion = int(row.choices.size());
                row.choices.push_back(&art);
            }
            if (!row.choices.empty() || !current.empty()) rows.push_back(std::move(row));
        }
    }

    bool can_fill() const
    {
        return std::any_of(rows.begin(),rows.end(),[](const Row& r) { return r.suggestion >= 0; });
    }

    bool fill()
    {
        for (auto& r : rows) if (r.suggestion >= 0) {
            r.selected = r.suggestion;
            if (!ini.Put_String("UnitArt",r.role->name,r.choices[r.selected]->type.c_str())) return false;
            r.suggestion = -1;
            changed = true;
        }
        return true;
    }

    Row* row() { return std::size_t(unit) < rows.size() ? &rows[unit] : nullptr; }
    const UnitArtChoice* selected()
    {
        auto* r = row();
        return r && std::size_t(r->selected) < r->choices.size() ? r->choices[r->selected] : nullptr;
    }
};

struct Picker {
    Draft& draft;
    Screen video{800,600};
    HWND handle = nullptr;
    SetupResult result = SetupResult::pending;
    bool inspect = false;

    ~Picker() { if (handle) OwnerDraw::End_Dialog(handle); }
    HWND item(int id) const { return GetDlgItem(handle,id); }

    void update()
    {
        const auto* row = draft.row();
        const auto* current = draft.selected();
        const auto value = row ? art_choice(draft.ini,*row->role) : std::string();
        const char* message = current ? "Pick an image, then use Apply to save changes." : no_art;
        if (current && current->details.find("(partial)") != std::string::npos)
            message = "Uses built-in graphics for missing infantry actions.";
        auto name = row ? std::string(i18n::translate("Current graphic")) + "    " +
                          (value.empty() ? i18n::translate("Built-in") : value) : "";
        SetDlgItemTextA(handle,item_text,name.c_str());
        SetDlgItemTextA(handle,hint,i18n::translate(message));
        EnableWindow(item(assign),current != nullptr);
        EnableWindow(item(preview),current != nullptr);
        EnableWindow(item(builtin),!value.empty());
        EnableWindow(item(fill_unset),draft.can_fill());
        EnableWindow(item(apply),draft.changed);
    }

    bool list_graphics()
    {
        auto* row = draft.row();
        auto box = item(graphics);
        SendMessageA(box,LB_RESETCONTENT,0,0);
        if (row) {
            for (const auto* art : row->choices) {
                auto name = art->type + "    " + art->file;
                if (art->recommended == row->role->name)
                    name = std::string(i18n::translate("Suggested")) + "    " + name;
                if (SendMessageA(box,LB_ADDSTRING,0,LPARAM(name.c_str())) < 0) return false;
            }
            if (!row->choices.empty()) SendMessageA(box,LB_SETCURSEL,row->selected,0);
        }
        update();
        return true;
    }

    static INT_PTR CALLBACK process(HWND h, UINT msg, WPARAM w, LPARAM l)
    {
        auto* d = reinterpret_cast<Picker*>(GetWindowLongPtrA(h,GWLP_USERDATA));
        if (!d || msg != WM_COMMAND) return OwnerDraw::Default_Dialog_Proc(h,msg,w,l);
        auto& draft = d->draft;
        const int id = LOWORD(w), code = HIWORD(w);
        if (id == back || id == IDCANCEL) d->result = SetupResult::back;
        else if (id == units && code == LBN_SELCHANGE) {
            draft.unit = int(SendDlgItemMessageA(h,units,LB_GETCURSEL,0,0));
            if (!d->list_graphics()) d->result = SetupResult::error;
        } else if (id == graphics && code == LBN_SELCHANGE) {
            if (auto* row = draft.row()) row->selected = int(SendDlgItemMessageA(h,graphics,LB_GETCURSEL,0,0));
            d->update();
        } else if (id == apply && draft.changed) d->result = SetupResult::start;
        else if (id == fill_unset && draft.can_fill()) {
            if (!draft.fill() || !d->list_graphics()) d->result = SetupResult::error;
            else SetDlgItemTextA(h,hint,i18n::translate("Use Apply to save or Back to discard."));
        } else if (id == preview && draft.selected()) {
            d->inspect = true;
            d->result = SetupResult::start;
        } else if (id == assign || id == IDOK || id == builtin || (id == graphics && code == LBN_DBLCLK)) {
            auto* row = draft.row();
            auto* chosen = draft.selected();
            if (!row || (!chosen && id != builtin)) return TRUE;
            if (!set_art_choice(draft.ini,*row->role,id == builtin ? "" : chosen->type))
                d->result = SetupResult::error;
            else {
                row->suggestion = -1;  // Respect an explicit switch back to built-in graphics, too.
                draft.changed = true;
                d->update();
                SetDlgItemTextA(h,hint,i18n::translate("Use Apply to save or Back to discard."));
            }
        } else return OwnerDraw::Default_Dialog_Proc(h,msg,w,l);
        return TRUE;
    }

    bool open()
    {
        if (!video.draw([](Canvas c) {
            c.box(0,0,800,600,dark);
            c.box(624,0,176,600,rgb(0x121f2b));
            c.box(624,0,1,600,border);
            c.box(639,138,156,3,cyan);
            c.box(34,36,48,4,cyan);
            c.label(34,54,"Unit graphics",paper,4);
            c.box(34,530,552,1,border);
        })) return false;
        handle = OwnerDraw::Begin_Dialog(297,process,0);
        if (!handle) return false;
        SetWindowLongPtrA(handle,GWLP_USERDATA,LONG_PTR(this));
        // Opening this picker releases the menu font and the mounted MIX
        // archives. Translate controls here, leaving local names untouched.
        SetDlgItemTextA(handle,1684,i18n::translate("Unit graphics"));
        SetDlgItemTextA(handle,title,i18n::translate("Unit"));
        SetDlgItemTextA(handle,assign,i18n::translate("Use selected"));
        SetDlgItemTextA(handle,back,i18n::translate("Back"));
        MoveWindow(item(1684),638,1,156,21,FALSE);
        MoveWindow(item(title),34,96,194,28,FALSE);
        MoveWindow(item(units),34,130,194,352,FALSE);
        MoveWindow(item(hint),34,542,552,28,FALSE);
        MoveWindow(item(assign),638,170,156,37,FALSE);
        MoveWindow(item(back),638,555,156,37,FALSE);
        auto control = [&](int id, const char* type, const char* name, DWORD style, int x, int y, int w, int height) {
            return CreateWindowExA(0,type,i18n::translate(name),WS_CHILD | WS_VISIBLE | style,x,y,w,height,
                                    handle,HMENU(id),GetModuleHandleA(nullptr),nullptr);
        };
        auto button = [&](int id, const char* text, int y) {
            return control(id,"Button",text,WS_TABSTOP | BS_OWNERDRAW,638,y,156,37);
        };
        if (!control(graphics,"ListBox","",WS_TABSTOP | LBS_NOINTEGRALHEIGHT | LBS_HASSTRINGS |
                     LBS_OWNERDRAWFIXED | LBS_NOTIFY,242,130,344,352) ||
            !control(subtitle,"Static","Local graphics",SS_CENTER | SS_CENTERIMAGE,242,96,344,28) ||
            !control(item_text,"Static","",SS_CENTERIMAGE,34,490,552,28) ||
            !button(preview,"Preview image",217) || !button(builtin,"Use built-in",264) ||
            !button(fill_unset,"Fill unset",311) || !button(apply,"Apply",458)) return false;
        SetWindowLongA(item(units),GWL_STYLE,GetWindowLongA(item(units),GWL_STYLE) | WS_TABSTOP);
        for (int id : {units,graphics}) SendDlgItemMessageA(handle,id,LB_SETITEMHEIGHT,0,25);
        for (const auto& row : draft.rows) {
            const char* text = i18n::translate(row.role->label);
            if (SendDlgItemMessageA(handle,units,LB_ADDSTRING,0,LPARAM(text)) < 0) return false;
        }
        if (!draft.rows.empty()) SendDlgItemMessageA(handle,units,LB_SETCURSEL,draft.unit,0);
        if (!list_graphics()) return false;
        OwnerDraw::Display_Dialog(handle);
        SetFocus(item(draft.rows.empty() ? back : units));
        return window::repaint();
    }

    SetupResult run()
    {
        while (MainWindow && IsWindowVisible(handle) && result == SetupResult::pending) {
            Windows_Message_Handler();
            if (result == SetupResult::pending) SDL_Delay(12);
        }
        if (!MainWindow) return SetupResult::leave;
        return result == SetupResult::pending ? SetupResult::back : result;
    }
};
} // namespace

SetupResult unit_art_dialog()
try {
    Draft draft;
    current_art_choices(draft.ini);
    const auto available = unit_art_choices();
    draft.populate(available);
    for (;;) {
        bool inspect;
        {
            Picker picker{draft};
            if (!picker.open()) return SetupResult::error;
            const auto result = picker.run();
            if (result != SetupResult::start) return result;
            inspect = picker.inspect;
        }
        if (!inspect) {
            return save_art_choices(draft.ini) == ArtProfileResult::saved ?
                SetupResult::start : SetupResult::error;
        }
        // The viewer needs sole ownership of the DirectDraw surfaces.
        auto* art = draft.selected();
        if (!art) return SetupResult::error;
        const auto* name = art->file.c_str();
        if (art->file.size() >= 4 && !strcasecmp(name + art->file.size()-4,".VXL"))
            voxel_view(name,false);
        else image_view(name,false);
        if (!MainWindow) return SetupResult::leave;
    }
} catch (const std::exception& error) {
    std::fprintf(stderr,"ra2: cannot select local unit graphics: %s\n",error.what());
    return SetupResult::error;
}

bool exercise_unit_art_dialog()
{
    // Use generated entries. This check must not inspect or write saved choices.
    Draft draft;
    {
        Picker empty{draft};
        if (!empty.open() || IsWindowEnabled(empty.item(apply)) || IsWindowEnabled(empty.item(assign)) ||
            IsWindowEnabled(empty.item(preview)) || IsWindowEnabled(empty.item(builtin)) ||
            IsWindowEnabled(empty.item(fill_unset))) return false;
    }
    draft.ini.Put_String("InfantryImages","Walker","Initial");
    draft.ini.Put_Bool("InfantryShadows","Walker",false);
    draft.ini.Put_String("Cameos","Walker","Original");
    draft.ini.Put_String("Cameos","Fixer","Other");
    const std::vector<UnitArtChoice> all{
        {"Infantry","First","Alpha","A.SHP","",{"Walker","Fixer"},"Walker"},
        {"Infantry","Second","Beta","B.SHP","",{"Walker","Fixer"},"Fixer"},
        {"Aircraft","Plane","Fly","Test.VXL","",{"Kite"},"Kite"},
        {"Vehicle","Truck","Load","Load.VXL","",{"Collector","Constructor"},"Collector"},
        {"Vehicle","Crane","Lift","Lift.VXL","",{"Collector","Constructor"},"Constructor"}};
    draft.populate(all);
    if (draft.rows.size() != 5) return false;
    Picker picker{draft};
    if (!picker.open()) return false;
    auto says = [&](int id, const char* key) {
        char label[256]{};
        return GetDlgItemTextA(picker.handle,id,label,sizeof(label)) &&
               std::string(label) == i18n::translate(key);
    };
    if (!says(title,"Unit") || !says(subtitle,"Local graphics") || !says(assign,"Use selected") ||
        !says(preview,"Preview image") || !says(builtin,"Use built-in") ||
        !says(apply,"Apply") || !says(back,"Back") || !says(fill_unset,"Fill unset") ||
        !IsWindowEnabled(picker.item(fill_unset)) ||
        !says(hint,"Pick an image, then use Apply to save changes.")) return false;
    auto click = [&](int id, int row = -1) {
        HWND control = picker.item(id);
        RECT rect{};
        if (row >= 0 ? SendMessageA(control,LB_GETITEMRECT,row,LPARAM(&rect)) != 0 :
            !GetClientRect(control,&rect)) return false;
        POINT p{(rect.left+rect.right)/2,(rect.top+rect.bottom)/2};
        if (!ClientToScreen(control,&p) || !ScreenToClient(MainWindow,&p) || !events::push_click(p)) return false;
        Windows_Message_Handler();
        return true;
    };
    return click(graphics,1) && !draft.changed && draft.selected() == &all[1] &&
           click(assign) && draft.changed && IsWindowEnabled(picker.item(apply)) &&
           says(hint,"Use Apply to save or Back to discard.") &&
           art_choice(draft.ini,*draft.row()->role) == "Second" &&
           !draft.ini.Is_Present("Cameos","Walker") && !draft.ini.Is_Present("InfantryImages","Walker") &&
           !draft.ini.Is_Present("InfantryShadows","Walker") && draft.ini.Is_Present("Cameos","Fixer") &&
           click(units,4) && draft.selected() == &all[2] && click(units,0) && draft.selected() == &all[1] &&
           click(builtin) && !draft.ini.Is_Present("UnitArt","Walker") &&
           click(units,2) && click(graphics,1) && click(assign) &&
           click(units,3) && draft.selected() == &all[4] && click(assign) && click(builtin) &&
           click(fill_unset) && !IsWindowEnabled(picker.item(fill_unset)) &&
           says(hint,"Use Apply to save or Back to discard.") &&
           !draft.ini.Is_Present("UnitArt","Walker") && !draft.ini.Is_Present("UnitArt","Fixer") &&
           draft.ini.Is_Present("Cameos","Fixer") && !draft.ini.Is_Present("UnitArt","Constructor") &&
           art_choice(draft.ini,*draft.rows[2].role) == "Crane" &&
           art_choice(draft.ini,*draft.rows[4].role) == "Plane" &&
           click(back) && picker.result == SetupResult::back;
}
} // namespace ra2::game
