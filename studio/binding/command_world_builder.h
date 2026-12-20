#pragma once
#include "command_map.h"
#include "command_world_match.h"
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/input_event.hpp>
#include <godot_cpp/classes/panel_container.hpp>

// The authoring scene owns its camera and controls. CommandMap stays usable on its own.
class CommandWorldBuilder : public godot::Node3D {
	GDCLASS(CommandWorldBuilder, godot::Node3D);

	CommandMap *map = nullptr;
	godot::Camera3D *camera = nullptr;
	godot::Node3D *rail = nullptr, *look = nullptr;
	godot::Label *title = nullptr, *counts = nullptr, *status = nullptr;
	godot::Label *actions = nullptr, *shortcuts = nullptr;
	godot::MeshInstance3D *outline = nullptr;
	godot::PackedVector2Array drag;
	int tool = 0, shape = 0, biome = 0;
	double radius = 7, strength = 2, road_width = 3;
	bool auto_play = true;
	bool flight_hud = true;
	CommandWorldMatch match;
	void preview(const godot::Vector2 &at);
	void choose(int mode);
	godot::String operation() const;
	godot::PanelContainer *header = nullptr, *footer = nullptr;
	godot::MeshInstance3D *marker = nullptr;
	godot::String folder = "res://worlds/main", brush, message;
	godot::Vector2 focus;
	double distance = 0, yaw = 0, pitch = 0;
	int selected = -1, view = 0;
	struct Change {
		godot::String name;
		int index;
		godot::Transform3D before;
		bool floating;
		enum Action { ADD, MOVE, REMOVE, LAND, LAUNCH } action;
	};
	std::vector<Change> history;

	void changed();
	void update_camera();
	void refresh();
	bool ready() const;
	bool hit(const godot::Vector2 &screen, godot::Vector2 &at) const;
	void select(const godot::Vector2 &at);
	void record(Change::Action action);
	void discard();

protected:
	static void _bind_methods();

public:
	void _ready() override;
	void _process(double delta) override;
	void _unhandled_input(const godot::Ref<godot::InputEvent> &event) override;
	void frame(int preset);
	bool open_world(const godot::String &name);
	godot::Dictionary report() const;
	bool place(const godot::String &name, const godot::Vector2 &at);
	bool shift(const godot::Vector2 &at, double turn);
	bool erase();
	bool undo();
	bool commit();
	bool stroke(const godot::String &kind, const godot::PackedVector2Array &points, double size, double power);
	bool skirmish();
	bool flyover(double seconds);
	void stop_flight();
	bool orders(const godot::Vector2 &at);
	bool recruit();
	void leave_match();
};
