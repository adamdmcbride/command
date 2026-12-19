// SPDX-License-Identifier: MIT
#pragma once
// Shared Windows test utilities. Isolate all game and log writes.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
#include <sstream>
namespace fs = std::filesystem;
using std::string;
using std::wstring;

static void require(bool ok, const string &what) {
    if (!ok)
        throw std::runtime_error(what);
}
static string read(const fs::path &p) {
    std::ifstream f(p);
    require(f.good(), "Missing " + p.string());
    return {std::istreambuf_iterator<char>(f), {}};
}
static void write(const fs::path &p, const string &text) {
    std::ofstream f(p);
    f << text;
    f.close();
    require(f.good(), "Cannot write " + p.string());
}
static void checkHash(const fs::path &p, const string &expected) {
    std::ifstream in(p, std::ios::binary);
    require(in.good(), "Missing " + p.string());
    struct Sha {
        BCRYPT_ALG_HANDLE algorithm{};
        BCRYPT_HASH_HANDLE hash{};
        ~Sha() {
            if (hash)
                BCryptDestroyHash(hash);
            if (algorithm)
                BCryptCloseAlgorithmProvider(algorithm, 0);
        }
    } sha;
    require(BCryptOpenAlgorithmProvider(&sha.algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 &&
                BCryptCreateHash(sha.algorithm, &sha.hash, nullptr, 0, nullptr, 0, 0) == 0,
            "SHA-256 setup");
    std::array<unsigned char, 65536> block;
    while (in.read(reinterpret_cast<char *>(block.data()), block.size()) || in.gcount())
        require(BCryptHashData(sha.hash, block.data(), static_cast<ULONG>(in.gcount()), 0) == 0,
                "Hashing " + p.string());
    unsigned char digest[32];
    require(in.eof() && BCryptFinishHash(sha.hash, digest, sizeof(digest), 0) == 0,
            "Reading " + p.string());
    const char *hex = "0123456789ABCDEF";
    string actual;
    for (auto c : digest) {
        actual += hex[c / 16];
        actual += hex[c % 16];
    }
    require(actual == expected, "Wrong release or data: " + p.string() + " SHA256=" + actual);
}

// Use the shared PC's existing turn directories when installed in command-build.
// Never clear someone else's locks, including stale ones.
struct Turns {
    std::vector<fs::path> held;
    const string owner = "Command Pascal " + std::to_string(GetCurrentProcessId());
    void take(const fs::path &parent, const char *id) {
        const auto p = parent / id;
        require(fs::create_directory(p), "Busy: " + p.string());
        held.push_back(p);
        write(p / "owner.txt", owner);
    }
    ~Turns() {
        for (auto it = held.rbegin(); it != held.rend(); ++it) {
            try {
                if (read(*it / "owner.txt") == owner) {
                    fs::remove(*it / "owner.txt");
                    fs::remove(*it);
                }
            } catch (const std::exception &e) {
                std::cerr << "Check turn " << *it << " " << e.what() << '\n';
            }
        }
    }
};
static void env(const wchar_t *name, const wchar_t *value) {
    require(SetEnvironmentVariableW(name, value) != 0, "Failed to set child environment");
}
class GameProcess {
    PROCESS_INFORMATION p{};
    fs::path folder;
public:
    GameProcess() = default;
    GameProcess(const GameProcess &) = delete;
    GameProcess &operator=(const GameProcess &) = delete;
    void start(const fs::path &exe, const fs::path &cwd, const wstring &args,
               const fs::path &dir, bool suspended=false) {
        require(!p.hProcess, "Game already running");
        folder=dir;
        wstring command = L"\"" + exe.wstring() + L"\" " + args;
        STARTUPINFOW si{sizeof(si)};
        require(CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE,
                               suspended ? CREATE_SUSPENDED : 0, nullptr, cwd.c_str(), &si, &p) != 0,
                "Unable to launch " + exe.string());
    }
    void resume() {
        require(ResumeThread(p.hThread)==1, "Game resume failed");
    }
    void wait(DWORD timeoutMs) {
        DWORD result = WaitForSingleObject(p.hProcess, timeoutMs);
        if (result == WAIT_TIMEOUT) {
            TerminateProcess(p.hProcess, 124);
            WaitForSingleObject(p.hProcess, 5000);
        }
        DWORD code = 1;
        GetExitCodeProcess(p.hProcess, &code);
        write(folder / "exit.txt", std::to_string(code) + "\n");
        require(result == WAIT_OBJECT_0 && code == 0, "Game timeout or failure in " + folder.string());
    }
    ~GameProcess() {
        if (!p.hProcess) return;
        if (WaitForSingleObject(p.hProcess,0)==WAIT_TIMEOUT) {
            TerminateProcess(p.hProcess,124);
            WaitForSingleObject(p.hProcess,5000);
        }
        CloseHandle(p.hThread);
        CloseHandle(p.hProcess);
    }
};
static void game(const fs::path &exe, const fs::path &cwd, const wstring &args, const fs::path &folder,
                 bool check, DWORD timeoutMs=90000) {
    GameProcess child;
    child.start(exe,cwd,args,folder);
    child.wait(check ? timeoutMs : INFINITE);
}
static bool has(const string &s, const string &part) { return s.find(part) != s.npos; }
