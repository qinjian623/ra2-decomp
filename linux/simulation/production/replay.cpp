// SPDX-License-Identifier: GPL-3.0-or-later
#include "replay.h"
#include "game_save.h"
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <windows.h>

namespace ra2::simulation::production {
namespace {
using Result = ReplayResult;
// Keep the original slot names for the built-in 940-cell practice field.
// Selected maps get separate slots keyed by their starts and terrain.
constexpr char version[] = "RA2-ORDERS-1";
constexpr char section[] = "Software\\ra2-decomp\\Orders";
constexpr int max_orders = 100000;
constexpr int max_frame = 24 * 60 * 60 * 30;
constexpr DWORD max_size = 6 * 1024 * 1024;

std::string slot(const State& state)
{
    std::string name=state.result == Outcome::training ? "Production" : "Skirmish";
    if (state.map_id) name+="_Map1_"+std::to_string(state.map_id);
    return name;
}

struct Key {
    HKEY handle = nullptr;
    ~Key() { if (handle) RegCloseKey(handle); }
};

Result read_orders(const State& state, std::string& bytes)
{
    Key key;
    auto error = RegOpenKeyExA(HKEY_CURRENT_USER, section, 0, KEY_READ, &key.handle);
    DWORD size = 0, type = 0;
    if (!error) error = RegQueryValueExA(key.handle, slot(state).c_str(), nullptr, &type, nullptr, &size);
    if (error == ERROR_FILE_NOT_FOUND) return Result::missing;
    if (error) return Result::io_error;
    if (!size || size > max_size || type != REG_BINARY) return Result::incompatible;
    bytes.resize(size);
    if (RegQueryValueExA(key.handle, slot(state).c_str(), nullptr, &type,
                         reinterpret_cast<BYTE*>(bytes.data()), &size)) return Result::io_error;
    if (size != bytes.size() || type != REG_BINARY) return Result::incompatible;
    return Result::ok;
}

// Compare the actual simulation result before continuing. Pointers, engine
// object layouts and any translated interface text stay out of the file.
std::string snapshot(const State& s)
{
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setprecision(std::numeric_limits<double>::max_digits10);
    out << s.frame << ' ' << s.credits << ' ' << s.supply << ' ' << s.drain << ' '
        << s.ore << ' ' << s.cargo << ' ' << int(s.result) << ' ' << s.squads << ' '
        << int(s.ready) << ' ' << s.cells.size() << '\n';
    for (const auto& o : s.offers)
        out << "P " << int(o.phase) << ' ' << o.cost << ' ' << o.count << ' ' << o.percent << ' '
            << o.width << ' ' << o.height << '\n';
    for (const auto& d : s.deposits)
        out << "D " << d.x << ' ' << d.y << ' ' << d.amount << '\n';
    for (const auto& a : s.actors)
        out << "A " << a.id << ' ' << a.enemy << ' ' << int(a.item) << ' ' << a.index << ' '
            << a.x << ' ' << a.y << ' ' << a.width << ' ' << a.height << ' '
            << a.health << ' ' << a.maximum << ' ' << a.moving << ' ' << a.repairing << ' '
            << a.selling << ' ' << a.cargo << ' ' << a.targeting << ' ' << a.mission << '\n';
    for (const auto& a : s.actors) {
        if (a.group) out << "G " << a.id << ' ' << a.group << '\n';
        if (s.map_id) out << "Z " << a.id << ' ' << a.altitude << '\n';
    }
    for (const auto& p : s.shots)
        out << "S " << p.x << ' ' << p.y << ' ' << p.altitude << '\n';
    return out.str();
}
} // namespace

bool Replay::Order::valid() const
{
    switch (action) {
    case Action::order:
    case Action::suspend:
    case Action::cancel:
        return subject >= 0 && subject <= int(Item::power) && !x && !y;
    case Action::sell:
    case Action::repair:
        return (subject == int(Item::yard) || subject == int(Item::barracks) ||
                subject == int(Item::workshop) || subject == int(Item::refinery) ||
                subject == int(Item::power)) && !x && !y;
    case Action::place:
    case Action::move:
        return (action == Action::place ? !subject : subject > 0) && x >= 0 && x < 512 && y >= 0 && y < 512;
    case Action::attack: return subject > 0 && x > 0 && !y;
    case Action::stop:
    case Action::guard: return subject > 0 && !x && !y;
    case Action::group:
        return subject >= 1 && subject <= group_count && !x && !y && !members.empty();
    case Action::harvest: return !subject && !x && !y;
    }
    return false;
}

bool Replay::Order::execute(State& state) const
{
    switch (action) {
    case Action::order: return order(state, Item(subject));
    case Action::suspend: return suspend(state, Item(subject));
    case Action::cancel: return cancel(state, Item(subject));
    case Action::sell: return sell(state, Item(subject));
    case Action::repair: return repair(state, Item(subject));
    case Action::place: return place(state, x, y);
    case Action::move:
        for (const auto& unit : state.actors)
            if (unit.id == subject) return move(state, unit.item, unit.index, x, y);
        return false;
    case Action::attack: return attack(state, subject, x);
    case Action::guard: return guard(state, subject);
    case Action::stop: return stop(state, subject);
    case Action::harvest: return harvest(state);
    case Action::group: return assign_group(state, subject, members);
    }
    return false;
}

bool Replay::issue(State& state, Action action, Item item)
{
    return issue(state, action, int(item));
}

bool Replay::issue(State& state, Action action, int subject, int x, int y)
{
    Order command{state.frame, action, subject, x, y, {}};
    if (!command.valid() || !command.execute(state)) return false;
    remember(std::move(command));
    return true;
}

void Replay::remember(Order&& order)
{
    if (orders.size() + member_count + order.members.size() >= max_orders) {
        full = true;
        return;
    }
    member_count += int(order.members.size());
    orders.push_back(std::move(order));
}

bool Replay::assign(State& state, int group, const std::vector<int>& members)
{
    if (!assign_group(state,group,members)) return false;
    remember({state.frame, Action::group, group, 0, 0, members});
    return true;
}

ReplayResult Replay::save(const State& state) const
{
    if (full || state.frame > max_frame) return Result::limit;
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << version << ' ' << slot(state) << ' ' << state.frame << ' ' << orders.size() << '\n';
    for (const auto& o : orders) {
        out << o.frame << ' ' << int(o.action) << ' ' << o.subject << ' ' << o.x << ' ' << o.y;
        if (o.action == Action::group) {
            out << ' ' << o.members.size();
            for (int id : o.members) out << ' ' << id;
        }
        out << '\n';
    }
    out << snapshot(state);
    const auto bytes = out.str();
    if (bytes.size() > max_size) return Result::limit;
    Key key;
    auto error = RegCreateKeyExA(HKEY_CURRENT_USER, section, 0, nullptr, REG_OPTION_NON_VOLATILE,
                                 KEY_SET_VALUE, nullptr, &key.handle, nullptr);
    if (!error) error = RegSetValueExA(key.handle, slot(state).c_str(), 0, REG_BINARY,
        reinterpret_cast<const BYTE*>(bytes.data()), bytes.size());
    if (error == ERROR_ACCESS_DENIED) return Result::read_only;
    return error ? Result::io_error : Result::ok;
}

ReplayResult Replay::play(State& state, int frame, const Progress& progress) const
{
    if (!reset(state)) return Result::failed;
    auto order = orders.begin();
    for (;;) {
        while (order != orders.end() && order->frame == state.frame) {
            if (!order->execute(state)) return Result::incompatible;
            ++order;
        }
        if (state.frame == frame) return Result::ok;
        if (progress && state.frame % 256 == 0 && !progress(state.frame, frame))
            return Result::cancelled;
        if (!step(state)) return Result::incompatible;
    }
}

ReplayResult Replay::load(State& state, const Progress& progress)
{
    std::string bytes;
    auto error = read_orders(state, bytes);
    if (error != Result::ok) return error;
    std::istringstream in(bytes);
    in.imbue(std::locale::classic());
    int frame, count;
    std::string format, mode;
    if (!(in >> format >> mode >> frame >> count) || in.get() != '\n' ||
        format != version || mode != slot(state) || frame < 0 || frame > max_frame ||
        count < 0 || count > max_orders) return Result::incompatible;
    Replay saved;
    int previous = 0;
    for (int i=0; i<count; ++i) {
        int action;
        Order o{};
        if (!(in >> o.frame >> action >> o.subject >> o.x >> o.y) ||
            o.frame < previous || o.frame > frame || action < 0 || action > int(Action::group))
            return Result::incompatible;
        o.action = Action(action);
        if (o.action == Action::group) {
            int n;
            if (!(in >> n) || n < 1 || n > max_orders-count-saved.member_count)
                return Result::incompatible;
            o.members.resize(n);
            for (int& id : o.members) if (!(in >> id) || id < 1) return Result::incompatible;
        }
        if (!o.valid() || in.get() != '\n') return Result::incompatible;
        previous = o.frame;
        saved.remember(std::move(o));
    }
    const auto start = in.tellg();
    if (start < 0 || std::size_t(start) >= bytes.size()) return Result::incompatible;

    // A stale file or cancelled load must not destroy a player's current game
    // or replace their separate F5 checkpoint.
    Checkpoint backup;
    const int before = state.frame;
    const bool finished = state.finished();
    if (!finished && !backup.save()) return Result::io_error;
    error = saved.play(state, frame, progress);
    if (error == Result::ok) {
        if (!bytes.compare(start, std::string::npos, snapshot(state))) {
            *this = std::move(saved);
            return Result::ok;
        }
        error = Result::incompatible;
    }
    if (error == Result::failed) return error;
    if (finished ? play(state, before, {}) != Result::ok : !backup.load(state))
        return Result::failed;
    return error;
}
} // namespace ra2::simulation::production
