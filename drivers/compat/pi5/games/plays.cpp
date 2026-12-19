// Private Linux ARM64 lab only. Connect exclusively to a fresh, isolated Xvfb.
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <ifaddrs.h>
#include <iomanip>
#include <iostream>
#include <memory>
#include <openssl/evp.h>
#include <sstream>
#include <stdexcept>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>
extern "C" {
int XTestFakeButtonEvent(Display *, unsigned, Bool, unsigned long);
int XTestFakeKeyEvent(Display *, unsigned, Bool, unsigned long);
}
namespace fs = std::filesystem;
using std::string;
using Pixels = std::vector<unsigned long>;
void require(bool ok, const string &msg) {
    if (!ok)
        throw std::runtime_error(msg);
}
void pause_ms(int n) { std::this_thread::sleep_for(std::chrono::milliseconds(n)); }
Display *lab_display() {
    utsname os{};
#ifdef COMMAND_R26_BOARD64
    require(getuid() == 1000 && geteuid() == 1000 && !uname(&os) && string(os.machine) == "aarch64" &&
                string(os.release) == "7.4.0-rc6-command-pi5-r26",
            "r26 context required");
#else
    require(getuid() != 0 && !uname(&os) && string(os.machine) == "aarch64" &&
                string(os.release).find("command-pi") == string::npos,
            "requires disposable ARM64 VM");
#endif
    std::ifstream ids("/proc/self/uid_map");
    // Bubblewrap uses an intermediate user namespace. Its inner map ends at
    // UID 0 in that parent. The outer launcher verifies the host UID separately.
    unsigned inside, outside, length;
    require((ids >> inside >> outside >> length) && inside == getuid() &&
                (outside == inside || outside == 0) && length == 1 && (ids >> std::ws).eof(),
            "private user namespace");
    ifaddrs *list = nullptr;
    require(!getifaddrs(&list), "interface list");
    for (auto it = list; it; it = it->ifa_next)
        require(string(it->ifa_name) == "lo", "network must be isolated");
    freeifaddrs(list);
    const char *name = getenv("DISPLAY");
    require(name && name[0] == ':' && name[1] &&
                string(name + 1).find_first_not_of("0123456789") == string::npos,
            "local display only");
    Display *d = XOpenDisplay(name);
    require(d, "open display");
    ucred peer{};
    socklen_t n = sizeof(peer);
    struct stat s{}, t{};
    require(!getsockopt(ConnectionNumber(d), SOL_SOCKET, SO_PEERCRED, &peer, &n) &&
                peer.uid == getuid() && peer.pid > 1,
            "X server identity");
    auto path = "/proc/" + std::to_string(peer.pid) + "/exe";
    require(!stat(path.c_str(), &s) && !stat("/usr/bin/Xvfb", &t) && s.st_dev == t.st_dev &&
                s.st_ino == t.st_ino,
            "private Xvfb only");
    require(DisplayWidth(d, 0) == 800 && DisplayHeight(d, 0) == 640 && DefaultDepth(d, 0) == 24,
            "screen size");
    return d;
}
struct Case {
    string key, image, runtime, title;
    int width, height;
};
const Case cases[] = {
    {"board32", "/board32.exe", "/libwow64fex.so", "WineMine", 154, 201},
    {"board64", "/board64.exe", "/libarm64ecfex.so", "WineMine", 154, 201},
    {"xdemineur", "/usr/games/xdemineur", "/bin/FEX", "", 661, 432},
    {"xgalaga", "/usr/games/xgalaga", "/bin/FEX", "XGalaga", 468, 596},
};
struct Asset {
    string path;
    struct stat st{};
    explicit Asset(string file, const string &expected) : path(fs::canonical(file).string()) {
        require(!stat(path.c_str(), &st) && S_ISREG(st.st_mode), "asset identity");
        std::ifstream in(path, std::ios::binary);
        std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> digest(EVP_MD_CTX_new(), EVP_MD_CTX_free);
        require(in && digest && EVP_DigestInit_ex(digest.get(), EVP_sha256(), nullptr) == 1,
                "open asset");
        std::array<char, 65536> buf{};
        while (in.read(buf.data(), buf.size()) || in.gcount())
            require(EVP_DigestUpdate(digest.get(), buf.data(), in.gcount()) == 1, "hash");
        unsigned char data[32]{};
        require(in.eof() && EVP_DigestFinal_ex(digest.get(), data, nullptr) == 1, "read asset");
        std::ostringstream hex;
        for (auto b : data)
            hex << std::hex << std::setfill('0') << std::setw(2) << static_cast<unsigned>(b);
        require(hex.str() == expected, "unexpected " + fs::path(path).filename().string() + " digest");
    }
    bool matches(const string &line) const {
        if (!line.ends_with(" " + path))
            return false;
        unsigned maj = 0, min = 0;
        unsigned long long inode = 0;
        return sscanf(line.c_str(), "%*s %*s %*s %x:%x %llu", &maj, &min, &inode) == 3 &&
               maj == major(st.st_dev) && min == minor(st.st_dev) && inode == st.st_ino;
    }
};
string env(const char *name) {
    auto p = getenv(name);
    require(p && *p == '/', string(name) + " requires an absolute path");
    return p;
}
struct Inputs {
    Asset game, runtime;
    string launch;
};
Inputs identify(const Case &test) {
    if (test.runtime == "/bin/FEX") {
        Asset game(env("FEX_ROOTFS") + test.image,
                   test.key == "xgalaga"
                       ? "014791cdd25d50f27ca930ac3795973bc4e1050ed9ce7ddc3678793b7580bb70"
                       : "c93edf7b73af25596fe57b700079f219a1ec7ae29f4a18303e3814b717186d9b");
        Asset runtime(env("FEX_BIN"), "99cad02b906c12f472c7a0bcacf803d125734b5beab05bf7b9fd6e665c6e0ec1");
        return {game, runtime, runtime.path};
    }
    auto base = env("PROTON_DIR");
    Asset launcher(base + "/proton", "6de153556453698d38c49ad7a6c8d7528134181f6b9e9c5fd240a0b9e38130d0");
    bool i386 = test.key == "board32";
    Asset game(fs::current_path().string() + test.image,
               i386 ? "672fe1acf4028bfd86dcc2fea3d859758c81ada7fac30832d41b8551d44f2b5d"
                    : "fe4c2760cb6aba698c3e5ab8a2549dc629ed9c12775e4918dea666ba2f03983c");
    Asset runtime(base + "/files/lib/wine/aarch64-unix" + test.runtime,
                  i386 ? "5cb6ec65904fa9364c8bcd3472ca8f0da0f774c0cd62a0e5a8095305861c939c"
                       : "83c88a5dd3065d66cde1c9d653e6dc602eca2fe56227ed2974bf610f70a2b0fd");
    return {game, runtime, launcher.path};
}
string mapped(const Inputs &inputs) {
    string pid;
    for (auto const &entry : std::filesystem::directory_iterator("/proc")) {
        auto id = entry.path().filename().string();
        if (id.find_first_not_of("0123456789") != string::npos)
            continue;
        std::ifstream maps(entry.path() / "maps");
        bool app = false, runtime = false;
        for (string row; getline(maps, row);) {
            if (row.find(" r-xp ") == string::npos && row.find(" r-xs ") == string::npos)
                continue;
            app |= inputs.game.matches(row);
            runtime |= inputs.runtime.matches(row);
        }
        if (app && runtime) {
            require(pid.empty(), "multiple clients");
            pid = id;
        }
    }
    return pid;
}
Window only_window(Display *d, const Case &game) {
    Window a{}, b{}, *wins{}, target{};
    unsigned count{};
    require(XQueryTree(d, DefaultRootWindow(d), &a, &b, &wins, &count), "window inventory");
    for (unsigned k = 0; k < count; k++) {
        XWindowAttributes w{};
        if (!XGetWindowAttributes(d, wins[k], &w) || w.map_state != IsViewable || w.c_class == InputOnly)
            continue;
        char *title{};
        XFetchName(d, wins[k], &title);
        XClassHint ch{};
        XGetClassHint(d, wins[k], &ch);
        bool matches = game.title.empty() ? (ch.res_name && game.image == ch.res_name)
                                          : (title && game.title == title);
        XFree(title);
        XFree(ch.res_class);
        XFree(ch.res_name);
        if (w.width < 3 || w.height < 3)
            continue;
        // Wine menu height depends on the fonts in this clean prefix.
        const bool board = game.title == "WineMine";
        const bool height = board ? (w.height >= 190 && w.height <= 218) : w.height == game.height;
        if (target || !matches || w.width != game.width || !height) {
            target = 0;
            break;
        }
        target = wins[k];
    }
    XFree(wins);
    return target;
}
struct Session {
    Display *d;
    Window win;
    const Case &game;
    const Inputs &inputs;
    string pid;
    void check() { require(only_window(d, game) == win && mapped(inputs) == pid, "target changed"); }
    Pixels frame(int x, int y, int w, int h) {
        XImage *im = XGetImage(d, win, x, y, w, h, AllPlanes, ZPixmap);
        require(im, "read pixels");
        Pixels v;
        v.reserve(w * h);
        for (int j = 0; j < h; j++)
            for (int i = 0; i < w; i++)
                v.push_back(XGetPixel(im, i, j));
        XDestroyImage(im);
        return v;
    }
    void click(int x, int y, int button) {
        check();
        XWarpPointer(d, None, win, 0, 0, 0, 0, x, y);
        XSync(d, False);
        require(XTestFakeButtonEvent(d, button, True, 0) && XTestFakeButtonEvent(d, button, False, 30),
                "click");
        XSync(d, False);
        pause_ms(170);
    }
    void key(KeySym k, int hold = 45) {
        check();
        auto code = XKeysymToKeycode(d, k);
        require(code && XTestFakeKeyEvent(d, code, True, 0) && XTestFakeKeyEvent(d, code, False, hold),
                "key");
        XSync(d, False);
        pause_ms(110);
    }
    void close() {
        check();
        if (game.key == "xgalaga") {
            XTestFakeKeyEvent(d, XKeysymToKeycode(d, XK_Shift_L), True, 0);
            key(XK_q);
            XTestFakeKeyEvent(d, XKeysymToKeycode(d, XK_Shift_L), False, 0);
            XSync(d, False);
            return;
        }
        XEvent e{};
        e.xclient.type = ClientMessage;
        e.xclient.window = win;
        e.xclient.format = 32;
        e.xclient.message_type = XInternAtom(d, "WM_PROTOCOLS", False);
        e.xclient.data.l[0] = XInternAtom(d, "WM_DELETE_WINDOW", False);
        e.xclient.data.l[1] = CurrentTime;
        require(XSendEvent(d, win, False, NoEventMask, &e), "close message");
        XSync(d, False);
    }
};
size_t delta(const Pixels &a, const Pixels &b) {
    require(a.size() == b.size(), "sample size");
    size_t n = 0;
    for (size_t i = 0; i < a.size(); ++i)
        n += a[i] != b[i];
    return n;
}
void board(Session &s) {
    bool linux_game = s.game.key == "xdemineur";
    XWindowAttributes a{};
    require(XGetWindowAttributes(s.d, s.win, &a), "board geometry");
    std::cout << "window=" << a.width << "x" << a.height << std::endl;
    const int x = linux_game ? 15 : 5, y = linux_game ? 81 : a.height - 149, w = linux_game ? 21 : 16;
    auto tile = [&](int i) { return s.frame(x + i * w, y, w, w); };
    int i = 0;
    for (int k = 1; k < 8; ++k) {
        if (tile(k) == tile(k - 1)) {
            i = k;
            break;
        }
    }
    require(i > 0, "no pair of starting cells");
    auto before = tile(i), other = tile(i - 1);
    int cx = x + i * w + w / 2, cy = y + w / 2;
    s.click(cx, cy, 3);
    auto flag = tile(i);
    s.click(cx, cy, 3);
    auto next = tile(i);
    if (next != before)
        s.click(cx, cy, 3);
    auto reset = tile(i);
    std::cout << "mark=" << delta(before, flag) << " cycle=" << delta(flag, next)
              << " restored=" << delta(before, reset) << " adjacent=" << delta(other, tile(i - 1))
              << std::endl;
    require(delta(before, flag) >= 8 && delta(flag, next) >= 8 && before == reset && other == tile(i - 1),
            "mark and restore");
    s.click(cx, cy, 1);
    auto played = tile(i);
    require(delta(played, before) >= 8 && played != flag, "reveal cell");
    std::cout << "reveal=" << delta(played, before) << std::endl;
}
int ship(Session &s) {
    for (int attempt = 0; attempt < 12; ++attempt) {
        auto pixels = s.frame(0, 575, 468, 21);
        int best = 0, pos = -1, sum = 0;
        for (int x = 0; x < 468; ++x) {
            for (int y = 0; y < 21; ++y) {
                sum += pixels[468 * y + x] != 0;
                if (x >= 25)
                    sum -= pixels[468 * y + x - 25] != 0;
            }
            if (sum > best) {
                best = sum;
                pos = x - 12;
            }
        }
        if (best >= 80) {
            std::cout << " cluster=" << pos << "/" << best << std::flush;
            return pos;
        }
        pause_ms(30);
    }
    throw std::runtime_error("player not visible");
}
void arcade(Session &s) {
    auto area = [&] { return s.frame(0, 15, 468, 550); };
    auto start = area();
    s.key(XK_k);
    pause_ms(1200);
    auto play = area();
    int initial = ship(s);
    s.key(XK_Right, 340);
    s.key(XK_space, 160);
    int moved = ship(s);
    s.key(XK_p);
    pause_ms(140);
    int paused = ship(s);
    s.key(XK_Left, 280);
    int held = ship(s);
    s.key(XK_p);
    s.key(XK_Left, 300);
    int resumed = ship(s);
    auto resume1 = area();
    pause_ms(240);
    auto resume2 = area();
    std::cout << " startup=" << delta(start, play) << " resumed=" << delta(resume1, resume2) << std::endl;
    require(delta(start, play) > 500 && delta(resume1, resume2) > 100 && initial >= 216 &&
                initial <= 252 && moved > initial + 24 && std::abs(moved - paused) < 10 &&
                std::abs(paused - held) < 5 && resumed < held - 20,
            "play, pause and resume");
}
int main(int argc, char **argv) try {
    require(argc == 2, "one case name required");
    auto it = std::find_if(std::begin(cases), std::end(cases), [&](auto &x) { return x.key == argv[1]; });
    require(it != std::end(cases), "unknown case");
    alarm(128);
    auto d = lab_display();
    const string root = fs::current_path();
    require(env("HOME") == root + "/home" && env("XDG_RUNTIME_DIR") == root + "/run" &&
                env("STEAM_COMPAT_DATA_PATH") == root + "/prefix" &&
                env("STEAM_COMPAT_CLIENT_INSTALL_PATH") == root + "/home/.local/share/Steam",
            "private lab paths");
#ifdef COMMAND_R26_BOARD64
    require(it->key == "board64" && root == "/test" && !getenv("WAYLAND_DISPLAY") &&
                !getenv("LD_PRELOAD"),
            "r26 isolated board64 only");
    Asset guard("/usr/local/lib/command-os/command-fex-compat",
                "2884fea46828ccfe68dd296a30d96c5dcf62c983ade4e2aaa8c1c1d07bf698f3");
    int inherited{};
    pid_t check = fork();
    require(check >= 0, "guard child");
    if (check == 0) {
        execl(guard.path.c_str(), guard.path.c_str(), "--check-inherited", nullptr);
        _exit(127);
    }
    require(waitpid(check, &inherited, 0) == check && WIFEXITED(inherited) && WEXITSTATUS(inherited) == 0,
            "missing inherited guard");
#endif
    auto inputs = identify(*it);
    pid_t proc = fork();
    require(proc >= 0, "child process");
    if (proc == 0) {
        unsetenv("LD_LIBRARY_PATH");
        auto path = inputs.launch.c_str();
        if (it->key == "xgalaga")
            execl(path, path, it->image.c_str(), "-window", "-nosound", "-keyboard", nullptr);
        else if (it->key == "xdemineur")
            execl(path, path, it->image.c_str(), nullptr);
        else
            execl(path, path, "run", inputs.game.path.c_str(), nullptr);
        _exit(127);
    }
    Window win = 0;
    string pid;
    for (int i = 0; i < 900; ++i) {
        pause_ms(100);
        int early{};
        require(waitpid(proc, &early, WNOHANG) == 0, "launcher exited early");
        win = only_window(d, *it);
        if (win) {
            pid = mapped(inputs);
            if (!pid.empty())
                break;
        }
    }
    require(win, "no unique game window");
    require(!pid.empty(), "no matched game and runtime mappings");
    Session s{d, win, *it, inputs, pid};
    s.check();
    std::cout << "game=" << it->key << " pid=" << pid << " runtime=" << it->runtime << std::endl;
    XSetInputFocus(d, win, RevertToParent, CurrentTime);
    XSync(d, False);
    pause_ms(350);
    try {
        if (it->key == "xgalaga")
            arcade(s);
        else
            board(s);
    } catch (...) {
        s.close();
        throw;
    }
    s.close();
    for (int i = 0; i < 80; ++i) {
        pause_ms(100);
        if (!only_window(d, *it) && mapped(inputs).empty()) {
            XCloseDisplay(d);
            int status{};
            require(waitpid(proc, &status, 0) == proc && WIFEXITED(status) && WEXITSTATUS(status) == 0,
                    "launcher exit");
            std::cout << "CLIENT_GONE launcher_exit=0" << std::endl;
            return 0;
        }
    }
    throw std::runtime_error("game did not exit");
} catch (const std::exception &ex) {
    std::cerr << ex.what() << std::endl;
    return 1;
}
