// Command OS r26 standalone entry. Start the guard before FEX or its server.
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <string>
#include <unistd.h>
#include <vector>
namespace {
bool busy() {
    DIR* d = opendir("/proc");
    if (!d) return true;
    bool active = false;
    while (dirent* ent = readdir(d)) {
        if (!ent->d_name[0] || ent->d_name[strspn(ent->d_name, "0123456789")]) continue;
        std::string p = std::string("/proc/") + ent->d_name + "/comm";
        char name[32]{};
        FILE* f = fopen(p.c_str(), "r");
        if (!f) continue;
        if (fgets(name, sizeof name, f) && !strncmp(name, "FEX", 3) &&
            std::to_string(getpid()) != ent->d_name) active = true;
        fclose(f);
        if (active) break;
    }
    closedir(d);
    return active;
}
}
int main(int argc, char** argv) {
    const char* guard = "/usr/local/lib/command-os/command-fex-compat";
    const char* base = getenv("HOME");
    if (argc < 2) { fputs("Usage: command-os-run-x86 PROGRAM [ARG...]\n",stderr); return 64; }
    if (!base || *base != '/' || getuid()!=1000 || geteuid()!=getuid()) return 78;
    if (busy()) { fputs("Close the running FEX session first.\n",stderr); return 75; }
    std::string dir = std::string(base) + "/.local/share/Steam/steamapps/common/FEX-Emu/usr/bin";
    if (access((dir + "/FEX").c_str(),X_OK)) dir = std::string(base) + "/.steam/steam/steamapps/common/FEX-Emu/usr/bin";
    if (access((dir + "/FEX").c_str(),X_OK)) dir = "/opt/command-os/fex/bin";
    std::string exe = dir + "/FEX";
    if (access(exe.c_str(),X_OK) || access((dir+"/FEXServer").c_str(),X_OK)) {
        fputs("No installed ARM64 FEX runtime and server found.\n",stderr); return 78;
    }
    if (setenv("FEX_ROOTFS","/usr/share/guestos/fex-mesa",0)) return 78;
    std::vector<char*> args{const_cast<char*>(guard),const_cast<char*>("--"),exe.data()};
    args.insert(args.end(),argv+1,argv+argc);
    args.push_back(nullptr);
    execv(guard,args.data());
    perror("Cannot start Command OS FEX guard");
    return 78;
}
