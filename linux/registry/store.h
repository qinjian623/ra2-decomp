// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <map>
#include <string>
#include <strings.h>
#include <windows.h>

namespace ra2::registry
{
struct IgnoreCase {
    bool operator()(const std::string &a, const std::string &b) const
    {
        return strcasecmp(a.c_str(), b.c_str()) < 0;
    }
};
struct Value {
    DWORD type;
    std::string bytes;
};
struct Record {
    std::string class_name;
    FILETIME changed{};
    std::map<std::string, Value, IgnoreCase> values;
};

// A transaction holds a lock on the directory, not the file which is
// replaced at commit. Registry names are stored as data, never as paths.
class Store
{
  public:
    Store() = default;
    Store(const Store &) = delete;
    Store &operator=(const Store &) = delete;
    ~Store();
    LSTATUS load(const std::string &directory, bool writing);
    LSTATUS save() const;
    std::map<std::string, Record, IgnoreCase> keys;

  private:
    int dir = -1;
};
constexpr size_t max_bytes = 16 * 1024 * 1024;
std::string config_directory();
} // namespace ra2::registry
