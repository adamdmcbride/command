// SPDX-License-Identifier: MIT
#include "../windows_test.h"

static void verify(const fs::path &folder, bool q2, bool on, bool test540 = false) {
    const auto log = read(folder / "layer.log");
    require(read(folder / "exit.txt") == "0\n" &&
                has(log, "device=NVIDIA GeForce GTX 1070 Ti pci=10de:1b82\n") &&
                has(log, q2 ? "create_device=0 translation=0\n" : "create_device=0 translation=1\n") &&
                !has(log, "_error="),
            "Missing target device, failed submit or failed present");
    auto images = folder / (q2 ? "baseq2/screenshots" : "id1");
    bool captured = false;
    for (auto &f : fs::directory_iterator(images))
        if (f.path().extension() == ".png" && f.file_size() > 1024)
            captured = true;
    require(captured, "No game screenshot");
    if (q2) {
        string console = read(folder / "baseq2/logs/console.log");
        auto pos = console.rfind(" frames,");
        require(pos != string::npos && has(console, "Using VK_KHR_ray_tracing_pipeline") &&
                    has(console, "Picked physical device 0: NVIDIA GeForce GTX 1070 Ti") &&
                    !has(console, "Device lost") &&
                    has(log, test540 ? "first_vkCmdTraceRaysKHR=480x540x2\n"
                                     : "first_vkCmdTraceRaysKHR=320x360x2\n"),
                "Q2RTX failed");
        auto summary = log.rfind("summary builds=");
        unsigned long long b, t, s, u, p;
        require(summary != string::npos &&
                    std::sscanf(log.c_str() + summary,
                                "summary builds=%llu traces=%llu shadows=%llu submits=%llu presents=%llu",
                                &b, &t, &s, &u, &p) == 5 &&
                    b > 0 && t > 0 && s == 0 && u > 0 && p >= 180,
                "Missing native trace submissions");
        if (test540) {
            const auto calls = log.rfind("post_dispatches=");
            unsigned long long post = 0;
            for (const auto *name : {"asvgf_taau", "asvgf_temporal", "asvgf_atrous",
                                     "asvgf_gradient_atrous", "asvgf_gradient_img", "asvgf_lf",
                                     "bloom_blur", "bloom_composite", "bloom_downscale",
                                     "checkerboard_interleave", "tone_mapping_apply",
                                     "tone_mapping_histogram"})
                require(has(log, string("post_kernel=") + name + "\n"),
                        string("Missing 960x540 kernel: ") + name);
            require(has(console, " 631 frames,") && t == 3155 && p >= 631 &&
                        has(log, "profile=q2rtx-1.8.1") && calls != string::npos &&
                        std::sscanf(log.c_str() + calls, "post_dispatches=%llu", &post) == 1 && post >= 631,
                    "Incomplete 960x540 replay or missing post-processing dispatches");
        }
        auto start = console.rfind('\n', pos) + 1;
        std::cout << console.substr(start, console.find('\n', pos) - start) << "\n" << log.substr(summary);
    } else {
        auto counters = log.rfind("gpu frame=384 ");
        auto calls = log.rfind("\nframes=384 ");
        unsigned rays = 0, blocked = 0, b = 0, t = 0, s = 0, u = 0;
        require(has(read(folder / "vkQuake.cfg"), on ? "r_rtshadows \"1\"" : "r_rtshadows \"0\"") &&
                    has(log, "pipeline=proof") && counters != string::npos && calls != string::npos &&
                    std::sscanf(log.c_str() + counters, "gpu frame=384 rays=%u blocked=%u", &rays,
                                &blocked) == 2 &&
                    std::sscanf(log.c_str() + calls,
                                "\nframes=384 builds=%u traces=%u shadows=%u submits=%u", &b, &t, &s,
                                &u) == 4 &&
                    u > 0 &&
                    (on ? (rays > blocked && blocked > 0 && b > 0 && t > 0 && t == s)
                        : (rays == 0 && blocked == 0 && b == 0 && t == 0 && s == 0 &&
                           !has(log, "first_vkCmdTraceRaysKHR"))),
                "Shadow counter or control mismatch in " + folder.string());
        std::cout << "frame 384: rays=" << rays << " blocked=" << blocked << " shadow dispatches=" << s
                  << "\n";
    }
}

static void run(const fs::path &root, const fs::path &session, bool q2, bool on, bool check,
                bool test540 = false) {
    const auto folder = session / (q2 ? "q2" : on ? "shadows" : "control");
    require(fs::create_directory(folder), "Output directory collision");
    env(L"COMMAND_PASCAL_PROFILE", test540 ? L"q2rtx-1.8.1" : q2 ? L"native" : L"vkquake-1.38");
    env(L"COMMAND_PASCAL_PROOF", check && !q2 ? L"1" : L"0");
    env(L"COMMAND_PASCAL_LOG", (folder / "layer.log").c_str());
    auto home = check ? folder : root / (test540 ? "q2-540-play" : q2 ? "q2-play" : "vk-play");
    fs::create_directories(home);
    std::cout << "Starting " << folder << std::endl;
    if (q2) {
        const auto base = root / "q2";
        auto exe = base / "q2rtx.exe";
        checkHash(exe, "2BE03E86B51519944F992623AC41635499AD967A28FDBBF4BC28B5EA367A7F58");
        wstring args = L"+set basedir \"" + base.wstring() + L"\" +set homedir \"" + home.wstring() +
                       L"\""
                       L" +set vid_geometry 1280x720 +set vid_fullscreen 0 +set sli 0 +set ray_tracing_api "
                       L"pipeline +set viewsize ";
        args += test540 ? L"75" : L"50";
        if (check) {
            args += L" +set vid_vsync 0 +set s_enable 0 +set developer 1 +set logfile 2 +set timedemo 1"
                    L" +demo q2demo1";
            args += test540 ? L" +wait 120 +screenshot +wait 541 +quit"
                            : L" +wait 180 +screenshot +wait 3 +quit";
        }
        game(exe, base, args, folder, check);
    } else {
        auto exe = root / "vkq/vkQuake.exe";
        checkHash(exe, "17E16BC88E32C612A7982E71394CCF29B0AB632E38F2933276C9622393157524");
        fs::create_directories(home / "id1");
        auto pak = home / "id1/pak0.pak";
        if (!fs::exists(pak))
            fs::copy_file(root / "pak0.pak", pak);
        checkHash(pak, "35A9C55E5E5A284A159AD2A62E0E8DEF23D829561FE2F54EB402DBC0A9A946AF");
        wstring args = L"-basedir . -device 1 -window ";
        if (check) {
            args += L"-width 640 -height 480 -nosound -nojoy -condebug";
            string cfg = on ? "r_rtshadows 1\n" : "r_rtshadows 0\n";
            cfg += "r_gpulightmapupdate 1\nvid_vsync 0\nhost_maxfps 60\nplaydemo demo1\n";
            for (int i = 0; i < 384; ++i)
                cfg += "wait\n";
            write(home / "id1/autoexec.cfg", cfg + "screenshot\nwait\nwait\nquit\n");
        } else
            args += L"-width 1280 -height 720 +r_rtshadows 1 +r_gpulightmapupdate 1";
        game(exe, home, args, folder, check);
    }
    if (check)
        verify(folder, q2, on, test540);
}
int wmain(int argc, wchar_t **argv) try {
    std::array<wchar_t, 32768> buf{};
    auto n = GetModuleFileNameW(nullptr, buf.data(), DWORD(buf.size()));
    require(n > 0 && n < buf.size(), "Cannot locate launcher");
    const fs::path root = fs::path(buf.data()).parent_path();
    const wstring arg = argc > 1 ? argv[1] : L"";
    if (argc == 3 && arg == L"--audit") {
        fs::path session = argv[2];
        verify(session / "shadows", false, true);
        verify(session / "control", false, false);
        verify(session / "q2", true, false);
        return 0;
    }
    if (argc == 3 && arg == L"--audit-540") {
        verify(fs::path(argv[2]) / "q2", true, true, true);
        return 0;
    }
    const bool play540 = arg == L"--q2-540";
    const bool test540 = arg == L"--verify-540";
    const bool check = arg == L"--verify" || test540;
    require(argc == 1 || (argc == 2 && (check || play540 || arg == L"--q2")),
            "Usage: command-rt [--q2 | --q2-540 | --verify | --verify-540 | --audit <results> | --audit-540 <results>]");
    require(fs::exists(root / "command_pascal.dll") && fs::exists(root / "VkLayer_command_pascal.json"),
            "Missing layer");
    Turns turns;
    auto parent = root.parent_path();
    if (parent.filename() == "command-build") {
        if (check)
            turns.take(parent, "pc.turn");
        turns.take(parent, "pc.gpu0");
        if (check) {
            turns.take(parent, "pc.gpu1");
            turns.take(parent, "pc.gpu2");
        }
    }
    auto session =
        root / "runs" / (std::to_string(GetTickCount64()) + "-" + std::to_string(GetCurrentProcessId()));
    require(fs::create_directories(session), "Session directory exists");
    env(L"VK_LOADER_DRIVERS_SELECT", L"*nv-vk64.json");
    env(L"VK_LAYER_PATH", root.c_str());
    env(L"VK_INSTANCE_LAYERS", L"VK_LAYER_COMMAND_pascal");
    if (test540) {
        run(root, session, true, true, true, true);
        write(session / "verified.txt", "GTX 1070 Ti Q2RTX 960x540 replay passed\n");
    } else if (check) {
        run(root, session, false, true, true);
        run(root, session, false, false, true);
        run(root, session, true, true, true);
        write(session / "verified.txt", "GTX 1070 Ti: vkQuake shadows on/off and Q2RTX pipeline passed\n");
    } else
        run(root, session, play540 || arg == L"--q2", true, false, play540);
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << std::endl;
    return 1;
}
