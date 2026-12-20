#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/class_db_singleton.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

class FlightChecks : public Node {
    GDCLASS(FlightChecks, Node);
    int stage = 0, fails = 0;
    Node *rail = nullptr;
    Camera3D *eye = nullptr;
    Node3D *ground = nullptr;
    Vector3 before;
    bool driving = false;
    double lens = 0;
    int64_t step = 0;
    Ref<RefCounted> world;
    bool blocked = false;
    void on_blocked() { blocked = true; }
    void check(bool result, const char *label) {
        if (!result) {
            fails++;
            UtilityFunctions::printerr("FAIL ", label);
        }
    }

  protected:
    static void _bind_methods() { ClassDB::bind_method(D_METHOD("get_step"), &FlightChecks::get_step); }

  public:
    int64_t get_step() const { return step; }
    void _ready() override {
        if (Node *land = get_node_or_null("Replay/Ground")) {
            Ref<ShaderMaterial> material = land->call("get_material");
            auto specialized = material->get_shader();
            check(specialized->has_meta("_flight_procedural"), "initial procedural shader");
            auto image = Image::create_empty(4, 4, false, Image::FORMAT_RGBA8);
            image->fill(Color(1, 0, 0, 1));
            auto mask = ImageTexture::create_from_image(image);
            land->call("set_mask", mask);
            check(material->get_shader() != specialized && bool(material->get_shader_parameter("masked")),
                  "restore mapped shader when edited");
            UtilityFunctions::print("FLIGHT material checks failed=", fails);
            get_tree()->quit(fails ? 1 : 0);
            return;
        }
        rail = get_node_or_null("Rail");
        eye = Object::cast_to<Camera3D>(get_node_or_null("Eye"));
        ground = Object::cast_to<Node3D>(get_node_or_null("Ground"));
        if (!rail || !eye || !ground) {
            get_tree()->quit(2);
            return;
        }
        before = eye->get_global_position();
        driving = eye->is_processing();
        lens = eye->get_fov();
        PackedFloat32Array h;
        for (int z = 0; z < 9; z++)
            for (int x = 0; x < 9; x++)
                h.push_back(x == 4 ? 5 : 0);
        ground->call("set_heights", h, 9, 9, 1.);
        ground->set_position(Vector3(10, 1, 10));
        PackedVector4Array p;
        p.push_back(Vector4(11, 3, 12, 50));
        p.push_back(Vector4(14, 3, 15, 65));
        p.push_back(Vector4(17, 3, 12, 80));
        auto *detached = Object::cast_to<Node>(ClassDB::instantiate("CommandFlight"));
        check(detached && !bool(detached->call("fly", eye, p, 2.)), "detached");
        memdelete(detached);
        check(!bool(rail->call("fly", eye, p, 0.)), "reject bad time");
        check(bool(rail->call("fly", eye, p, 2., Variant(), ground, Variant(), 0.75)), "valid flight");
        Dictionary result = rail->call("survey");
        check(int(result["samples"]) == 481 && double(result["max_lift"]) >= 3.74, "ridge between safe endpoints");
        check(bool(rail->call("seek", 1.)) && eye->get_global_position().is_equal_approx(Vector3(14, 6.75, 15)),
              "lift");
        check(Math::is_equal_approx(double(eye->get_fov()), 65.), "lens");
        check(bool(rail->call("sync", this, 60.)), "clock connected");
        set_process_priority(1200);
    }
    void _process(double) override {
        if (!rail)
            return;
        stage++;
        if (stage == 1) {
            check(eye->get_global_position().is_equal_approx(Vector3(11, 3, 12)), "rewind");
            step = 60;
        }
        if (stage == 2) {
            check(eye->get_global_position().is_equal_approx(Vector3(14, 6.75, 15)), "same pose");
            step = 0;
        }
        if (stage == 3) {
            check(eye->get_global_position().is_equal_approx(Vector3(11, 3, 12)), "second rewind");
            rail->call("stop");
            check(Dictionary(rail->call("survey")).is_empty(), "inactive");
            check(eye->get_global_position() == before && eye->get_fov() == lens && eye->is_processing() == driving,
                  "handback");
            world = Ref<RefCounted>(Object::cast_to<RefCounted>(ClassDB::instantiate("CommandPhysics")));
            if (world.is_valid()) {
                world->call("add_box", Vector3(1, 4, 4), Transform3D(Basis(), Vector3(0, 1, 0)), 0.);
                PackedVector4Array p;
                p.push_back(Vector4(-4, 1, 0, 70));
                p.push_back(Vector4(4, 1, 0, 70));
                check(bool(rail->call("fly", eye, p, 1., Variant(), Variant(), world)), "physics");
                Dictionary survey = rail->call("survey");
                check(survey.has("blocked_at"), "obstruction");
                check(!bool(rail->call("seek", 0.5)), "blocked seek");
                rail->call("stop");
                rail->connect("blocked", callable_mp(this, &FlightChecks::on_blocked));
                check(bool(rail->call("fly", eye, p, 0.01, Variant(), Variant(), world)), "short flight");
            } else
                check(false, "CommandPhysics missing");
        }
        if (stage == 5) {
            check(blocked, "automatic playback sweeps the last segment");
            check(eye->get_global_position() == before && eye->get_fov() == lens, "blocked handback");
            UtilityFunctions::print("FLIGHT checks failed=", fails);
            get_tree()->quit(fails ? 1 : 0);
        }
    }
};
