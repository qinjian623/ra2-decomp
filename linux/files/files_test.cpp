// SPDX-License-Identifier: GPL-3.0-or-later
#include "ra2_files.h"
#include "file_path.h"
#include "installed_release.h"
#include "optical_drives.h"
#ifndef __APPLE__
#include <sys/sysmacros.h>
#endif

#include <array>
#include <cerrno>
#include <climits>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace fs = std::filesystem;
namespace
{
#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr))                                                                               \
            throw std::runtime_error(std::string("line ") + std::to_string(__LINE__) +             \
                                     ": " #expr);                                                  \
    } while (false)

void unknown_release()
{
    using namespace ra2::files;
    // No commercial files are needed to test that a partial installation,
    // a matching length alone, and a linked executable remain unrecognized.
    auto unrecognized = [] {
        unsigned version = 123;
        InstalledRelease release;
        CHECK(!release.steam());
        CHECK(!steam_version(version) && version == 123);
    };
    unrecognized();
    for (const char* name : {"ra2.mix", "ra2md.mix", "language.mix", "langmd.mix",
                             "multimd.mix", "mapsmd03.mix", "movmd03.mix", "thememd.mix"})
        std::ofstream(name) << "test";
    unrecognized();
    std::ofstream("GameMD.exe") << "test";
    unrecognized();
    fs::resize_file("GameMD.exe", 5286208);
    unrecognized();
    fs::rename("GameMD.exe", "other");
    fs::create_symlink("other", "GameMD.exe");
    unrecognized();
}

void memory_files()
{
    using ra2::files::FileAlias;
    RawFileClass held;
    {
        FileAlias first("map packet", 10);
        FileAlias second("field", 5);
        CHECK(!fs::exists(first.name()));
        CHECK(!RawFileClass(first.name()).Open(FileClass::WRITE));
        CHECK(held.Open(first.name(), FileClass::READ));
        char text[8]{};
        CHECK(held.Read(text, 3) == 3 && std::string(text, 3) == "map");
        RawFileClass other(first.name());
        CHECK(other.Size() == 10 && other.Open());
        CHECK(other.Read(text, 4) == 4 && std::string(text, 4) == "map ");
        CHECK(RawFileClass(second.name()).Size() == 5);
    }
    CHECK(!RawFileClass(held.File_Name()).Is_Available());
    const auto clip = fs::absolute("开场 1.VQA");
    std::ofstream(clip) << "first";
    fs::create_symlink(clip, "symlink.vqa");
    for (const auto& invalid : {fs::absolute("symlink.vqa"), fs::current_path(), fs::path("relative.vqa")}) {
        bool failed = false;
        try { FileAlias unexpected(invalid.c_str()); }
        catch (const std::system_error&) { failed = true; }
        CHECK(failed);
    }
    std::string reference;
    {
        FileAlias movie(clip.c_str());
        reference = movie.name();
        CHECK(reference.find("/开场 1.VQA") != std::string::npos);
        fs::remove(clip);
        std::ofstream(clip) << "second";
        CHECK(!RawFileClass(movie.name()).Open(FileClass::WRITE));
        RawFileClass first(movie.name()), second(movie.name());
        CHECK(first.Size() == 5 && first.Open() && second.Open());
        char buffer[5]{};
        CHECK(first.Read(buffer, 3) == 3 && second.Read(buffer, 5) == 5);
        CHECK(std::string(buffer, 5) == "first");
    }
    CHECK(!RawFileClass(reference.c_str()).Is_Available());
    fs::remove("symlink.vqa");
    fs::remove(clip);
    char tail[8]{};
    CHECK(held.Read(tail, 7) == 7 && std::string(tail) == " packet");
}

struct Temp {
    fs::path cwd = fs::current_path();
    fs::path work;
    Temp()
    {
        char path[] = "files-test-XXXXXX";
        CHECK(mkdtemp(path));
        work = cwd / path;
        fs::current_path(work);
    }
    ~Temp()
    {
        fs::current_path(cwd);
        fs::remove_all(work);
    }
};

void optical_drives()
{
    const auto device = [](const char *name, int type, const char *id) {
        auto path = fs::path("block") / name;
        fs::create_directories(path / "device");
        std::ofstream(path / "device/type") << type;
        std::ofstream(path / "dev") << id;
    };
    device("sr1", 5, "11:1");
    device("sr0", 5, "11:0");
    device("sda", 0, "8:0");
    device("bad", 5, "incomplete");
    using ra2::files::detail::optical_drives;
    const auto tray = makedev(11,0);
    auto empty = optical_drives("block",{});
    CHECK(empty.size() == 2 && empty[0].device == tray && empty[0].mount.empty());
    const auto image = makedev(7,2);
    auto first = optical_drives("block",{{tray,"/mnt/old"},{image,"/mnt/archive"},{tray,"/mnt/old"}});
    CHECK(first.size() == 3 && first[0].mount == "/mnt/old" && first[1].mount.empty());
    CHECK(first[2].device == image);
    auto next = optical_drives("block",{{tray,"/media/second disc"}});
    CHECK(next.size() == 2 && next[0].device == tray && next[0].mount == "/media/second disc");
    CHECK(optical_drives("absent",{{image,"/mnt/image"}}).size() == 1);
    fs::remove_all("block");
}

std::string disk(const char *name)
{
    std::ifstream file(name, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), {});
}

void paths()
{
    fs::create_directories("Game/MiXFiles");
    std::ofstream("Game/MiXFiles/Movie.MIX") << "movie";
    RawFileClass file("game\\mixfiles\\MOVIE.mix");
    CHECK(file.Is_Available() && file.Is_Available(true));
    CHECK(file.Size() == 5);
    CHECK(!file.Is_Open());
    char bytes[8]{};
    CHECK(file.Read(bytes, 8) == 5 && !file.Is_Open());
    CHECK(std::string(bytes) == "movie");
    CHECK(file.Open(file.File_Name()));
    file.Close();
    auto absolute = fs::absolute("game/mixfiles/movie.mix");
    CHECK(file.Open(absolute.c_str()));
    file.Close();
    CHECK(file.Open("./Game//Mixfiles/movie.mix", FileClass::WRITE));
    CHECK(file.Write("new", 3) == 3);
    file.Close();
    CHECK(disk("Game/MiXFiles/Movie.MIX") == "new");
    if (fs::exists("Game/MiXFiles/movie.mix")) {
        // Case-insensitive filesystems must preserve the original entry.
        CHECK(fs::equivalent("Game/MiXFiles/movie.mix", "Game/MiXFiles/Movie.MIX"));
        CHECK(fs::directory_iterator("Game/MiXFiles")->path().filename() == "Movie.MIX");
    } else {
        std::ofstream("Game/MiXFiles/Movie.mix") << "other";
        CHECK(!file.Open("Game/Mixfiles/movie.mix"));
        CHECK(!file.Open("Game/Mixfiles/movie.mix", FileClass::WRITE));
        CHECK(!file.Delete());
        CHECK(file.Open("Game/Mixfiles/Movie.mix"));
        CHECK(file.Delete());
    }
    CHECK(file.Delete());
    CHECK(!file.Delete());

    std::ofstream("Game/Continue.SAV") << "saved";
    fs::permissions("Game/Continue.SAV", fs::perms::owner_read);
    CHECK(file.Open("game/continue.sav"));
    file.Close();
    CHECK(!file.Open(FileClass::WRITE) && !file.Open(FileClass::READ | FileClass::WRITE));
    CHECK(!file.Delete() && disk("Game/Continue.SAV") == "saved");
    fs::permissions("Game/Continue.SAV", fs::perms::owner_write, fs::perm_options::add);
    CHECK(file.Delete());

    std::ofstream("Outside") << "safe";
    fs::create_directory_symlink("..", "Game/Link");
    fs::create_symlink("../Outside", "Game/Alias");
    CHECK(mkfifo("Game/Pipe", 0600) == 0);
    for (const char *name :
         {"Game/../Outside", "Game\\..\\Outside", "Game/Link/Outside", "Game/Alias", "Game/Pipe",
          "Game", "Game/", ".", "D:\\file", "\\\\host\\file", "", "missing/child", "//bad"}) {
        CHECK(!file.Open(name));
        CHECK(!file.Is_Available(true));
        CHECK(!file.Open(name, FileClass::WRITE));
        CHECK(!file.Delete());
    }
    CHECK(disk("Outside") == "safe" && fs::is_symlink("Game/Alias"));
}

void unicode_paths()
{
    CHECK(fs::create_directory("Карты"));
    std::ofstream("Карты/Été.MAP") << "first";
    RawFileClass mixed("кАрТы\\ÉTÉ.map");
    CHECK(mixed.Is_Available() && mixed.Size() == 5);
    CHECK(mixed.Write("new", 3) == 3 && disk("Карты/Été.MAP") == "new");

    if (fs::exists("Карты/été.map")) {
        CHECK(fs::equivalent("Карты/été.map", "Карты/Été.MAP"));
    } else {
        // A byte-exact leaf wins. A third spelling must not pick either file.
        std::ofstream("Карты/été.map") << "other";
        RawFileClass exact("КАРТЫ/été.map");
        char text[6]{};
        CHECK(exact.Read(text, 5) == 5 && std::string(text) == "other");
        CHECK(!mixed.Open() && !mixed.Open(FileClass::WRITE) && !mixed.Delete());
        CHECK(disk("Карты/Été.MAP") == "new" && disk("Карты/été.map") == "other");
        CHECK(exact.Delete());
    }
    CHECK(mixed.Delete() && fs::remove("Карты"));

    // One non-BMP letter, one truncated sequence, and a real replacement
    // character must all stay distinct, regardless of the active locale.
    std::ofstream("\U00010428.yrm") << "map";
    const bool byte_names = bool(std::ofstream("\xe2\x80.yrm") << "bad");
    std::ofstream("\ufffd.yrm") << "text";
    CHECK(RawFileClass("\U00010400.YRM").Size() == 3);
    if (byte_names)
        CHECK(RawFileClass("\xe2\x80.YRM").Size() == 3);
    else
        CHECK(!RawFileClass("\xe2\x80.YRM").Is_Available());
    CHECK(!RawFileClass("\xe2\x81.YRM").Is_Available());
    CHECK(RawFileClass("\ufffd.YRM").Size() == 4);
}

void sharing()
{
    constexpr int update = FileClass::READ | FileClass::WRITE;
    constexpr char name[] = "Settings.Ini";
    std::ofstream(name) << "first";
    RawFileClass a("settings.ini"), b("SETTINGS.INI"), writer("sETTINGS.ini");
    CHECK(a.Open() && b.Open());
    char c{};
    CHECK(a.Read(&c, 1) == 1 && c == 'f');
    CHECK(b.Read(&c, 1) == 1 && c == 'f');
    CHECK(!writer.Open(FileClass::WRITE) && !writer.Open(update) && !writer.Delete());
    CHECK(!a.Delete() && !a.Is_Open() && b.Is_Open()); // Delete closes only its own handle.
    CHECK(!writer.Open(FileClass::WRITE) && disk(name) == "first");
    b.Close();

    CHECK(writer.Open(FileClass::WRITE) && writer.Write("save", 4) == 4);
    CHECK(writer.Is_Available() && writer.Is_Available(true) && writer.Size() == 4);
    bool rejected = false;
    try { ra2::files::FileAlias busy(fs::absolute(name).c_str()); }
    catch (const std::system_error& e) { rejected = e.code().value() == EWOULDBLOCK; }
    CHECK(rejected);
    // Drop the inherited copy. Only the parent's open file should exclude this child.
    const pid_t child = fork();
    CHECK(child >= 0);
    if (!child) {
        alarm(2);
        writer.Close();
        _exit(a.Open() || a.Open(FileClass::WRITE) || a.Open(update) || a.Delete() ? 1 : 0);
    }
    int status = 0;
    pid_t done;
    do {
        done = waitpid(child, &status, 0);
    } while (done < 0 && errno == EINTR);
    CHECK(done == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    CHECK(!a.Open() && !a.Open(FileClass::WRITE) && !a.Open(update) && !a.Delete());
    CHECK(writer.Write("!", 1) == 1);
    writer.Close();
    CHECK(disk(name) == "save!"); // A refused writer must not truncate the file.

    CHECK(a.Open(update) && a.Size() == 5 && a.Is_Available(true));
    CHECK(!b.Open() && !b.Open(update) && !b.Open(FileClass::WRITE) && !b.Delete());
    CHECK(a.Read(&c, 1) == 1 && c == 's' && a.Write("afe", 3) == 3);
    a.Close();
    char text[6]{};
    CHECK(b.Open() && b.Read(text, 5) == 5 && std::string(text) == "safe!");
    b.Close();
    // The external alias and each reader hold their own reference.
    {
        ra2::files::FileAlias alias(fs::absolute(name).c_str());
        CHECK(!writer.Open(update));
        CHECK(b.Open(alias.name(), FileClass::READ));
    }
    CHECK(!writer.Open(FileClass::WRITE) && !writer.Delete());
    b.Close();
    CHECK(writer.Delete() && !fs::exists(name) && !a.Is_Available());
}

template <class T> void round_trip()
{
    T f;
    char data[16]{};
    CHECK(!f.Is_Open() && !f.Open());
    CHECK(!f.Read(data, 1) && !f.Write("x", 1));
    CHECK(!f.Is_Available(true));
    CHECK(f.Set_Name("sample.bin") && f.Create());
    CHECK(f.Size() == 0);
    CHECK(f.Write("0123456789", 10) == 10 && !f.Is_Open());
    CHECK(!f.Open(0));
    CHECK(f.Open());
    CHECK(!f.Open(nullptr));
    CHECK(!f.Is_Open());
    CHECK(f.Set_Name("sample.bin"));
    CHECK(f.Open());
    CHECK(!f.Write("a", 1));
    CHECK(f.Size() == 10);
    CHECK(f.Seek(-3, SEEK_END) == 7);
    CHECK(f.Read(data, sizeof data) == 3 && std::string(data) == "789");
    CHECK(f.Read(data, 1) == 0);
    CHECK(f.Seek(-10, SEEK_CUR) == 0);
    CHECK(f.Read(data, -1) == 0);
    CHECK(f.Seek(0) == 0);
    f.Close();

    CHECK(f.Open(FileClass::READ | FileClass::WRITE));
    CHECK(f.Read(data, 1) == 1 && *data == '0');
    CHECK(f.Write("abc", 3) == 3);
    CHECK(f.Read(data, 1) == 1 && *data == '4');
    CHECK(f.Seek(0) == 5);
    const unsigned when = (44u << 25) | (2u << 21) | (29u << 16) | (16u << 11) | (15u << 5) | 4u;
    CHECK(f.Set_Date_Time(when));
    CHECK(f.Get_Date_Time() == when);
    CHECK(!f.Set_Date_Time(when + (1u << 16))); // 30 February
    f.Close();
    CHECK(!f.Get_Date_Time());
    CHECK(disk("sample.bin") == "0abc456789");
    CHECK(f.Delete());
    CHECK(!f.Is_Available());
}

template <class T> void subfiles()
{
    std::ofstream("pack.mix") << "head012345tail";
    T f("pack.mix");
    f.Bias(4, 6);
    CHECK(f.BiasStart == 4 && f.Size() == 6);
    CHECK(f.Open(FileClass::READ | FileClass::WRITE));
    CHECK(f.Seek(0) == 0);
    CHECK(f.Seek(-1, SEEK_END) == 5);
    CHECK(f.Seek(INT_MAX, SEEK_CUR) == 6);
    CHECK(f.Seek(INT_MIN, SEEK_SET) == 0);
    char data[12]{};
    CHECK(f.Read(data, 12) == 6 && std::string(data) == "012345");
    CHECK(f.Read(data, 1) == 0);
    CHECK(f.Seek(5, SEEK_SET) == 5);
    CHECK(f.Write("XY", 2) == 1);
    f.Bias(2, 8);
    CHECK(f.BiasStart == 6 && f.Size() == 4);
    CHECK(f.Read(data, 12) == 4 && std::string(data, 4) == "234X");
    f.Bias(0);
    CHECK(f.Size() == 14);
    CHECK(f.Seek(0) == 0);
    f.Close();
    CHECK(disk("pack.mix") == "head01234Xtail");
    f.Bias(4, 2);
    CHECK(f.Write("ABCD", 4) == 2);
    CHECK(disk("pack.mix") == "headAB234Xtail");
    f.Bias(0);
    f.Bias(13);
    CHECK(f.Read(data, 12) == 1 && *data == 'l');
    f.Bias(100);
    CHECK(f.Read(data, 12) == 0);
    CHECK(f.Delete());
}

void cache()
{
    std::array<char, 1024> scratch{};
    std::string payload(3100, ' ');
    for (std::size_t i = 0; i < payload.size(); ++i)
        payload[i] = static_cast<char>(i % 251);
    BufferIOFileClass file("cached");
    CHECK(!file.Cache(4, scratch.data()));
    CHECK(!file.Cache());
    CHECK(file.Cache(scratch.size(), scratch.data()));
    CHECK(file.Open(FileClass::WRITE));
    CHECK(file.Write(payload.data(), payload.size()) == int(payload.size()));
    CHECK(file.Commit() && !file.Commit());
    CHECK(disk("cached") == payload);
    file.Close();
    CHECK(file.Open());
    std::string actual(payload.size() + 10, '!');
    CHECK(file.Read(actual.data(), 17) == 17);
    file.Free(); // Must not free the stack buffer or lose unread data.
    CHECK(file.Seek(0) == 17);
    CHECK(file.Cache(1024));
    CHECK(file.Read(actual.data() + 17, actual.size() - 17) == int(payload.size()) - 17);
    CHECK(actual == payload + std::string(10, '!'));
    CHECK(file.Seek(-5, SEEK_END) == 3095);
    file.Close();
    file.Free();
    CHECK(file.Cache());
    CHECK(file.Open(FileClass::READ | FileClass::WRITE));
    CHECK(file.Seek(1000, SEEK_SET) == 1000);
    CHECK(file.Write("01234", 5) == 5);
    file.Free();
    CHECK(file.Seek(0) == 1005);
    CHECK(file.Cache(2048));
    CHECK(file.Read(actual.data(), 1) == 1 && actual[0] == payload[1005]);
    payload.replace(1000, 5, "01234");
    CHECK(disk("cached") == payload);
}
} // namespace

int main()
try {
    Temp temp;
    memory_files();
    optical_drives();
    paths();
    unicode_paths();
    sharing();
    round_trip<RawFileClass>();
    round_trip<BufferIOFileClass>();
    subfiles<RawFileClass>();
    subfiles<BufferIOFileClass>();
    cache();
    unknown_release();
} catch (const std::exception &e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}
