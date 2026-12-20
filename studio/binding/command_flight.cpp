// Presentation only. The replay owns time and the simulation owns all bodies.
#include <godot_cpp/classes/audio_stream_player.hpp>
#include <godot_cpp/classes/audio_stream_wav.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/class_db_singleton.hpp>
#include <godot_cpp/classes/display_server.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/quad_mesh.hpp>
#include <godot_cpp/classes/sphere_mesh.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/viewport_texture.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

using namespace godot;

extern "C" float flight_river(float);
extern "C" void flight_land(float *, uint32_t);
extern "C" void flight_mix(uint8_t *, size_t, const float (*)[4], size_t);

namespace {
template <class T> T *resolve_id(ObjectID id) { return Object::cast_to<T>(ObjectDB::get_instance(id)); }
ObjectID ref_id(Object *o) { return o ? ObjectID(o->get_instance_id()) : ObjectID(); }

struct Rail {
    PackedVector4Array keys; // xyz in world space, w in degrees
    double duration = 0;

    Vector4 sample(double t) const {
        int n = int(keys.size()) - 1;
        double at = std::clamp(t / duration, 0., 1.) * n;
        int i = std::min(int(at), n - 1);
        auto key = [&](int j) { return keys[std::clamp(j, 0, n)]; };
        return key(i).cubic_interpolate(key(i + 1), key(i - 1), key(i + 2), at - i);
    }
    Vector3 point(double t) const {
        Vector4 v = sample(t);
        return {v.x, v.y, v.z};
    }
    Vector3 direction(double t) const {
        double span = std::min(0.18, duration / 4);
        return (point(t + span) - point(t - span)).normalized();
    }
    double speed(double t) const {
        double a = std::max(0., t - 0.03), b = std::min(duration, t + 0.03);
        return point(a).distance_to(point(b)) / (b - a);
    }
    double bank(double t) const {
        Vector3 before = direction(std::max(0., t - 0.15));
        Vector3 after = direction(std::min(duration, t + 0.32));
        return std::clamp(-0.42 * before.cross(after).y, -0.55, 0.55);
    }
};

#include "command_flight_land.h"
#include "command_flight_capture.h"
} // namespace

class CommandFlight : public Node3D {
    GDCLASS(CommandFlight, Node3D);
    Rail rail;
    ObjectID camera, subject, terrain, physics, replay;
    double seconds = 0, hz = 60, margin = 0.65;
    bool playing = false, showcase = false;
    int64_t seed = 38;
    Landscape valley;
    Capture capture;
    Transform3D original;
    double lens = 0;
    bool driving = false;
    bool benchmark_audio = false;
    double draining = 0;
    void stop_audio() {
        if (auto *player = resolve_id<AudioStreamPlayer>(valley.audio)) {
            player->stop();
            player->set_stream(Ref<AudioStream>());
            valley.audio = ObjectID();
        }
    }

    // CommandLand is centred. A raw height field starts at the ground node.
    Vector3 above(Vector3 p) const {
        if (Node3D *ground = resolve_id<Node3D>(terrain)) {
            Vector3 local = ground->to_local(p);
            Vector2 middle;
            if (ground->has_method("get_middle"))
                middle = ground->call("get_middle");
            Vector2 at(local.x - middle.x, local.z - middle.y);
            double floor = ground->call("height_at", at);
            if (ground->has_method("depth_at") && double(ground->call("depth_at", at)) > 0)
                floor = std::max(floor, double(ground->call("wave_at", at)));
            local.y = std::max(double(local.y), floor + margin);
            p = ground->to_global(local);
        }
        if (Object *world = ObjectDB::get_instance(physics)) {
            Dictionary wet = world->call("water_at", p);
            if (wet.has("top"))
                p.y = std::max(double(p.y), double(wet["top"]) + margin);
        }
        return p;
    }
    bool blocked(Vector3 a, Vector3 b) const {
        Object *world = ObjectDB::get_instance(physics);
        if (!world || a.is_equal_approx(b))
            return false;
        Dictionary hit = world->call("sweep_sphere", margin * 0.5, a, b);
        return !hit.is_empty();
    }
    bool pose(double t, bool continuous) {
        Camera3D *eye = resolve_id<Camera3D>(camera);
        if (!eye || !eye->is_inside_tree() || rail.keys.is_empty())
            return false;
        if ((terrain.is_valid() && !resolve_id<Node3D>(terrain)) ||
            (physics.is_valid() && !ObjectDB::get_instance(physics)))
            return false;
        t = std::clamp(t, 0., rail.duration);
        Vector3 p = above(rail.point(t));
        if (continuous && blocked(eye->get_global_position(), p))
            return false;
        Vector3 look = rail.direction(t + std::min(0.08, (rail.duration - t) * 0.5));
        if (Node3D *goal = resolve_id<Node3D>(subject))
            look = goal->get_global_position() - p;
        if (look.length_squared() < 1e-8)
            look = Vector3(0, 0, -1);
        Vector3 up = std::abs(look.normalized().y) > 0.999 ? Vector3(0, 0, -1) : Vector3(0, 1, 0);
        Basis turn = Basis::looking_at(look, up).rotated(look.normalized(), rail.bank(t));
        eye->set_global_transform(Transform3D(turn, p));
        eye->set_fov(std::clamp(double(rail.sample(t).w), 10., 135.));
        seconds = t;
        if (showcase)
            valley.animate(t);
        return true;
    }

  protected:
    static void _bind_methods() {
        ClassDB::bind_method(D_METHOD("fly", "camera", "keys", "seconds", "look", "ground", "world", "clearance"),
                             &CommandFlight::fly, DEFVAL(nullptr), DEFVAL(nullptr), DEFVAL(nullptr), DEFVAL(0.65));
        ClassDB::bind_method(D_METHOD("seek", "seconds"), &CommandFlight::seek);
        ClassDB::bind_method(D_METHOD("sync", "replay", "steps_per_second"), &CommandFlight::sync);
        ClassDB::bind_method(D_METHOD("survey"), &CommandFlight::survey);
        ClassDB::bind_method(D_METHOD("stop"), &CommandFlight::stop);
        ClassDB::bind_method(D_METHOD("set_showcase", "on"), &CommandFlight::set_showcase);
        ClassDB::bind_method(D_METHOD("get_showcase"), &CommandFlight::get_showcase);
        ClassDB::bind_static_method("CommandFlight", D_METHOD("alpine", "seed"), &CommandFlight::alpine);
        ClassDB::bind_method(D_METHOD("set_seed", "value"), &CommandFlight::set_seed);
        ClassDB::bind_method(D_METHOD("get_seed"), &CommandFlight::get_seed);
        ADD_PROPERTY(PropertyInfo(Variant::INT, "seed"), "set_seed", "get_seed");
        ADD_PROPERTY(PropertyInfo(Variant::BOOL, "showcase"), "set_showcase", "get_showcase");
        ADD_SIGNAL(MethodInfo("finished"));
        ADD_SIGNAL(MethodInfo("blocked"));
        ADD_SIGNAL(MethodInfo("stopped"));
    }

  public:
    CommandFlight() { set_process_priority(1100); }
    void set_showcase(bool on) {
        if (!is_inside_tree())
            showcase = on;
    }
    static PackedFloat32Array alpine(int64_t n) { return Landscape::alpine(uint32_t(n)); }
    void set_seed(int64_t s) {
        if (!is_inside_tree())
            seed = s;
    }
    int64_t get_seed() const { return seed; }
    bool get_showcase() const { return showcase; }

    Dictionary survey() const {
        Dictionary report;
        if (!playing || rail.keys.is_empty())
            return report;
        int n = int(std::ceil(rail.duration * 240));
        double lift = 0, peak = 0;
        Vector3 last = above(rail.point(0));
        for (int i = 0; i <= n; i++) {
            double t = rail.duration * i / n;
            Vector3 raw = rail.point(t), p = above(raw);
            if (blocked(last, p) && !report.has("blocked_at"))
                report["blocked_at"] = t;
            if (p.y - raw.y > lift) {
                lift = p.y - raw.y;
                report["lift_at"] = t;
            }
            peak = std::max(peak, rail.speed(t));
            last = p;
        }
        report["max_lift"] = lift;
        report["peak_speed"] = peak;
        report["samples"] = n + 1;
        return report;
    }
    bool fly(Camera3D *eye, const PackedVector4Array &keys, double duration, Node3D *goal, Node3D *ground,
             Object *world, double clearance) {
        if (!is_inside_tree() || (showcase && (valley.bodies.is_null() || playing)) ||
            (goal && !goal->is_inside_tree()) || !eye || !eye->is_inside_tree() || keys.size() < 2 ||
            keys.size() > 8192 || !(duration >= 0.01 && duration <= 600) || !(clearance > 0 && clearance <= 100))
            return false;
        for (int i = 0; i < keys.size(); ++i)
            if (!keys[i].is_finite() || keys[i].w < 10 || keys[i].w > 135)
                return false;
        if (ground && (!ground->has_method("height_at") || !ground->has_method("get_size") ||
                       !ground->has_method("wave_at") || !ground->is_inside_tree()))
            return false;
        if (world && (!world->has_method("water_at") || !world->has_method("sweep_sphere")))
            return false;
        stop();
        original = eye->get_global_transform();
        lens = eye->get_fov();
        driving = eye->is_processing();
        eye->set_process(false);
        rail = {keys, duration};
        camera = ref_id(eye);
        terrain = ref_id(ground);
        physics = ref_id(world);
        subject = ref_id(goal);
        margin = clearance;
        playing = true;
        if (pose(0, false))
            return true;
        stop();
        return false;
    }
    bool seek(double t) {
        if (!std::isfinite(t) || !playing)
            return false;
        return pose(t, true);
    }
    bool sync(Object *source, double rate) {
        if (!playing || !source || !source->has_method("get_step") || !(rate > 0 && rate <= 1000))
            return false;
        replay = ref_id(source);
        hz = rate;
        return true;
    }
    void stop() {
        if (!playing)
            return;
        hand_back();
        emit_signal("stopped");
    }
    void hand_back() {
        if (Camera3D *eye = resolve_id<Camera3D>(camera)) {
            if (eye->is_inside_tree())
                eye->set_global_transform(original);
            eye->set_fov(lens);
            eye->set_process(driving);
        }
        playing = false;
        camera = subject = terrain = physics = replay = ObjectID();
    }
    void _exit_tree() override {
        if ((capture.film || capture.bench) &&
            RenderingServer::get_singleton()->is_connected("frame_post_draw", callable_mp(this, &CommandFlight::post)))
            RenderingServer::get_singleton()->disconnect("frame_post_draw", callable_mp(this, &CommandFlight::post));
        stop_audio();
        if (playing)
            hand_back();
    }
    void _ready() override {
        if (!showcase || Engine::get_singleton()->is_editor_hint())
            return;
        auto *eye = Object::cast_to<Camera3D>(get_node_or_null("Eye"));
        auto *ground = Object::cast_to<Node3D>(get_node_or_null("Ground"));
        if (!eye || !ground) {
            get_tree()->quit(2);
            return;
        }
        if (!capture.configure(seed)) {
            get_tree()->quit(9);
            return;
        }
        valley.build(this, ground, uint32_t(seed));
        if (!fly(eye, valley.track(), 16, nullptr, ground, nullptr, 0.8)) {
            get_tree()->quit(3);
            return;
        }
        UtilityFunctions::print("FLIGHT survey ", survey());
        if (!valley.sound(this, rail, capture.film, capture.bench)) {
            get_tree()->quit(8);
            return;
        }
        if (capture.film || capture.bench)
            RenderingServer::get_singleton()->connect("frame_post_draw", callable_mp(this, &CommandFlight::post));
    }
    void post() {
        if (capture.bench)
            capture.timing(this, rail.duration);
        else
            capture.read(this);
    }
    void _process(double dt) override {
        if (!playing)
            return;
        // Let the audio server release the last playback before quitting a timed run.
        if (capture.reported) {
            stop_audio();
            draining += dt;
            if (draining >= 0.25)
                get_tree()->quit();
            return;
        }
        double t = seconds + dt;
        if (replay.is_valid()) {
            Object *r = ObjectDB::get_instance(replay);
            if (!r) {
                stop();
                return;
            }
            t = double(r->call("get_step")) / hz;
        } else if (showcase) {
            t = capture.advance(this, rail, dt);
            if (capture.bench && !benchmark_audio && t > 0) {
                if (auto *player = resolve_id<AudioStreamPlayer>(valley.audio))
                    player->play(t);
                benchmark_audio = true;
            }
        }
        // Even a flight shorter than one frame must sweep its final segment.
        const bool complete = !replay.is_valid() && !showcase && t >= rail.duration;
        if (!pose(t, true)) {
            hand_back();
            emit_signal("blocked");
        } else if (complete) {
            hand_back();
            emit_signal("finished");
        }
    }
};
void register_command_flight() { GDREGISTER_CLASS(CommandFlight); }
