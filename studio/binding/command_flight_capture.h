// Live timing never reads pixels. For film, use --fixed-fps 240 so even the
// renderer's material clocks see exactly four intervals per output image.
struct Capture {
    bool film = false, bench = false, still = false, reuse = false;
    int first_draw = 0;
    int frame = 0, sub = 0, samples = 4, until = 960, saved = 0, reused = 0;
    uint64_t start = 0, last = 0;
    double live = 0;
    std::vector<double> times;
    std::vector<float> sum;
    String file, stamp, revision;
    float minimum_scale = 1.f;
    bool focused = true, reported = false;

    bool configure(int64_t seed) {
        auto args = OS::get_singleton()->get_cmdline_user_args();
        for (int i = 0; i < args.size(); i++) {
            String a = args[i];
            if (a == "--flight-bench")
                bench = true;
            if (a == "--flight-stills")
                still = true;
            if (a == "--flight-film")
                film = true;
            if (a.begins_with("--flight-frames="))
                until = std::clamp(int(a.get_slice("=", 1).to_int()), 1, 960);
        }
        if (int(bench) + int(still) + int(film) > 1)
            return false;
        if (bench)
            DisplayServer::get_singleton()->window_move_to_foreground();
        if (film) {
            auto add = [&](String path) {
                String digest = FileAccess::get_sha256(path);
                if (digest.length() != 64)
                    return false;
                revision += " " + digest;
                return true;
            };
            revision = String::num_int64(seed);
            if (!add(OS::get_singleton()->get_executable_path()) || !add("res://main.tscn") ||
                !add("res://project.godot"))
                return false;
            if (FileAccess::file_exists("res://libflight.dylib") && !add("res://libflight.dylib"))
                return false;
        }
        UtilityFunctions::print("FLIGHT GPU ", RenderingServer::get_singleton()->get_video_adapter_name());
        return true;
    }
    double advance(Node *node, const Rail &rail, double dt) {
        if (film) {
            if (frame >= until)
                return rail.duration;
            if (std::abs(dt - 1. / 240) > 0.00001) {
                UtilityFunctions::printerr("Flight film requires --fixed-fps 240, got ", dt, " at ", frame, " sub ",
                                           sub);
                node->get_tree()->quit(2);
                return 0;
            }
            if (sub == 0) {
                samples = (rail.speed(frame / 60.) > 25 || std::abs(rail.bank(frame / 60.)) > 0.18) ? 4 : 2;
                file = "user://highwater-" + String::num_int64(frame).pad_zeros(4) + ".ppm";
                stamp = "highwater-2 " + String::num_int64(frame) + " " + String::num_int64(samples) + " " +
                        String(node->get_viewport()->get_visible_rect().size) + " " +
                        RenderingServer::get_singleton()->get_video_adapter_name() + " " + revision + " ";
                String hash = FileAccess::file_exists(file) ? FileAccess::get_sha256(file) : String();
                reuse = hash.length() == 64 && FileAccess::file_exists(file + ".ok") &&
                        FileAccess::get_file_as_string(file + ".ok") == stamp + hash;
            }
            return (frame + (sub + 0.5) * 0.25) / 60.;
        }
        auto now = Time::get_singleton()->get_ticks_usec();
        if (!start)
            start = last = now;
        if (still && last != start && int(live * 2) != int((live + dt) * 2) && int((live + dt) * 2) % 4 == 2) {
            Ref<Image> image = node->get_viewport()->get_texture()->get_image();
            if (image.is_valid())
                image->save_png("user://view-" + String::num_int64(int(live + dt + 0.001)) + ".png");
        }
        last = now;
        live += dt;
        if (still && live >= rail.duration)
            reported = true;
        if (bench)
            return measured_start ? std::min((now - measured_start) * 1e-6, rail.duration) : 0.;
        return std::fmod(live, rail.duration);
    }
    uint64_t warmup_start = 0, measured_start = 0, previous_draw = 0;
    void timing(Node *node, double duration) {
        if (!start || reported)
            return;
        auto now = Time::get_singleton()->get_ticks_usec();
        // Cold pipeline compilation can outlast the entire rail. Anchor both
        // clocks to draw callbacks so startup cannot consume the timed flight.
        if (!warmup_start)
            warmup_start = now;
        if (bench && now - warmup_start >= 2000000) {
            if (!measured_start) {
                first_draw = Engine::get_singleton()->get_frames_drawn();
                measured_start = previous_draw = now;
                return;
            }
            minimum_scale = std::min(minimum_scale, node->get_viewport()->get_scaling_3d_scale());
            focused = focused && DisplayServer::get_singleton()->window_is_focused();
            times.push_back((now - previous_draw) * 0.001);
            previous_draw = now;
            if ((now - measured_start) * 1e-6 >= duration) {
                reported = true;
                double total = 0;
                int late = 0;
                for (double ms : times) {
                    total += ms;
                    late += (ms > 1000. / 60);
                }
                std::sort(times.begin(), times.end());
                UtilityFunctions::print(
                    "FLIGHT frames=", int(times.size()), " size=", node->get_viewport()->get_visible_rect().size,
                    " drawn=", Engine::get_singleton()->get_frames_drawn() - first_draw,
                    " startup_ms=", (warmup_start - start) * 0.001, " measured_ms=", total,
                    " fps=", (Engine::get_singleton()->get_frames_drawn() - first_draw) * 1000. / total,
                    " p95_ms=", times[(times.size() * 95 - 1) / 100], " p99_ms=", times[(times.size() * 99 - 1) / 100],
                    " over_budget=", late, " worst_ms=", times.back(), " scale_min=", minimum_scale,
                    " focused=", focused, " cap=", Engine::get_singleton()->get_max_fps(),
                    " vsync=", int(DisplayServer::get_singleton()->window_get_vsync_mode()),
                    " scale_end=", node->get_viewport()->get_scaling_3d_scale(),
                    " mode_end=", int(node->get_viewport()->get_scaling_3d_mode()));
                // Hold decisions don't emit a trace. Report the graph after
                // timing even if it kept the same settings for the whole run.
                auto *db = ClassDBSingleton::get_singleton();
                if (db->class_exists("CommandDrawing") && db->class_has_method("CommandDrawing", "graph"))
                    UtilityFunctions::print("FLIGHT_GRAPH ", JSON::stringify(db->class_call_static("CommandDrawing", "graph")));
            }
        }
    }
    void read(Node *node) {
        if (frame >= until || file.is_empty())
            return;
        if (!reuse && (samples == 4 || sub == 1 || sub == 2)) {
            Ref<Image> image = node->get_viewport()->get_texture()->get_image();
            if (image.is_null() || image->is_empty()) {
                node->get_tree()->quit(4);
                return;
            }
            image->convert(Image::FORMAT_RGB8);
            PackedByteArray data = image->get_data();
            auto *bytes = data.ptrw();
            int64_t size = data.size();
            if (sub == 0 || (samples == 2 && sub == 1))
                sum.assign(size, 0.f);
            if (size != int64_t(sum.size())) {
                node->get_tree()->quit(5);
                return;
            }
            static const auto light = []() {
                std::array<float, 256> table{};
                for (int i = 0; i < 256; i++) {
                    float a = i / 255.f;
                    table[i] = a <= 0.04045f ? a / 12.92f : std::pow((a + 0.055f) / 1.055f, 2.4f);
                }
                return table;
            }();
            for (int64_t i = 0; i < size; i++)
                sum[i] += light[bytes[i]];
            if (sub == (samples == 2 ? 2 : 3)) {
                // P6 keeps RGB lossless and avoids a PNG compression pass on the render thread.
                static const auto transfer = []() {
                    std::array<uint8_t, 65536> lut{};
                    for (unsigned i = 0; i < lut.size(); i++) {
                        double a = i / 65535.;
                        double v = a <= 0.0031308 ? 12.92 * a : 1.055 * std::pow(a, 1. / 2.4) - 0.055;
                        lut[i] = uint8_t(v * 255. + 0.5);
                    }
                    return lut;
                }();
                for (int64_t i = 0; i < size; i++)
                    bytes[i] = transfer[std::clamp(int(sum[i] * (65535.f / samples) + 0.5f), 0, 65535)];
                String header = "P6\n" + String::num_int64(image->get_width()) + " " +
                                String::num_int64(image->get_height()) + "\n255\n";
                Ref<FileAccess> output = FileAccess::open(file, FileAccess::WRITE);
                if (output.is_null() || !output->store_string(header) || !output->store_buffer(data)) {
                    node->get_tree()->quit(6);
                    return;
                }
                output->flush();
                if (output->get_error() != OK || output->get_length() != uint64_t(header.length() + size)) {
                    node->get_tree()->quit(6);
                    return;
                }
                output->close();
                String hash = FileAccess::get_sha256(file);
                Ref<FileAccess> ok = FileAccess::open(file + ".ok", FileAccess::WRITE);
                if (hash.length() != 64 || ok.is_null() || !ok->store_string(stamp + hash)) {
                    node->get_tree()->quit(7);
                    return;
                }
                saved++;
            }
        }
        if (++sub == 4) {
            sub = 0;
            frame++;
            reused += int(reuse);
            if (frame >= until) {
                UtilityFunctions::print("FLIGHT film saved=", saved, " reused=", reused);
                node->get_tree()->quit();
            }
        }
    }
};
