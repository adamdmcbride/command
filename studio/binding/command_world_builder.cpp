#include "command_world_builder.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/class_db_singleton.hpp>
#include <godot_cpp/classes/cylinder_mesh.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/input_event_mouse_motion.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/classes/v_box_container.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <algorithm>
#include <cmath>

using namespace godot;

static Label *line(VBoxContainer *box, int size, Color color) {
	Label *label = memnew(Label);
	box->add_child(label);
	label->add_theme_font_size_override("font_size", size);
	label->add_theme_color_override("font_color", color);
	label->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	return label;
}

void CommandWorldBuilder::_ready() {
	map = memnew(CommandMap);
	map->set_name("Map");
	add_child(map);
	camera = memnew(Camera3D);
	camera->set_name("Camera");
	camera->set_far(3000);
	add_child(camera);
	rail = Object::cast_to<Node3D>(ClassDBSingleton::get_singleton()->instantiate("CommandFlight"));
	ERR_FAIL_NULL(rail);
	rail->set_name("Flight");
	add_child(rail);
	look = memnew(Node3D);
	look->set_name("Focus");
	add_child(look);
	for (const char *signal : {"finished", "blocked", "stopped"})
		rail->connect(signal, callable_mp(this, &CommandWorldBuilder::stop_flight));
	marker = memnew(MeshInstance3D);
	Ref<CylinderMesh> disc;
	disc.instantiate();
	disc->set_height(0.14);
	disc->set_top_radius(1);
	disc->set_bottom_radius(1);
	Ref<StandardMaterial3D> ink;
	ink.instantiate();
	ink->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
	ink->set_albedo(Color(1.0, 0.66, 0.12));
	disc->set_material(ink);
	marker->set_mesh(disc);
	marker->hide();
	add_child(marker);
	outline = memnew(MeshInstance3D);
	outline->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	add_child(outline);
	set_process(false);

	auto panel = [&](PanelContainer *&bar) {
		bar = memnew(PanelContainer);
		add_child(bar);
		auto *box = memnew(VBoxContainer);
		bar->add_child(box);
		return box;
	};
	const Color mint(0.51, 0.95, 0.81), white(0.94, 0.96, 1.0);
	auto *top = panel(header);
	header->set_position(Vector2(16, 16));
	title = line(top, 15, mint);
	counts = line(top, 13, white);
	auto *bottom = panel(footer);
	footer->set_anchors_and_offsets_preset(Control::PRESET_BOTTOM_LEFT);
	footer->set_v_grow_direction(Control::GROW_DIRECTION_BEGIN);
	footer->set_offset(SIDE_LEFT, 16);
	footer->set_offset(SIDE_BOTTOM, -16);
	status = line(bottom, 14, mint);
	actions = line(bottom, 13, white);
	shortcuts = line(bottom, 13, white);
	map->connect("changed", callable_mp(this, &CommandWorldBuilder::changed));
	map->watch(folder);
	map->update_watch(true);
	refresh();
}

bool CommandWorldBuilder::ready() const {
	return map && !map->touring && !map->preview && !map->pending && !map->incomplete && map->opened == folder && map->about.get("stage", "") == Variant("ready");
}

void CommandWorldBuilder::changed() {
	selected = -1;
	message = "";
	if (!map->find(brush) && !map->models.empty()) {
		brush = map->models.front().first;
	}
	if (map->ground && (distance == 0 || map->preview)) {
		frame(0);
	}
	if (map->preview)
		auto_play = true;
	if (ready() && !bool(map->about.get("edited", false)) && !bool(map->about.get("skirmish", false)))
		auto_play = true;
	if (auto_play && ready() && bool(map->about.get("skirmish", false))) {
		auto_play = false;
		skirmish();
	}
	refresh();
}

Dictionary CommandWorldBuilder::report() const {
	Dictionary result;
	if (!map) {
		return result;
	}
	int64_t unique = 0, placed = 0, copies = 0, batches = 0;
	for (const auto &[_, model] : map->models) {
		int64_t triangles = 0;
		const Ref<ArrayMesh> mesh = model.mesh;
		if (mesh.is_valid()) {
			for (int i = 0; i < mesh->get_surface_count(); ++i) {
				if (mesh->surface_get_primitive_type(i) == Mesh::PRIMITIVE_TRIANGLES) {
					const int indices = mesh->surface_get_array_index_len(i);
					triangles += (indices ? indices : mesh->surface_get_array_len(i)) / 3;
				}
			}
		}
		unique += triangles;
		placed += triangles * model.places.size();
		copies += model.places.size();
		batches += model.nodes.size();
	}
	result["ready"] = ready();
	result["flying"] = map->touring;
	result["models"] = int64_t(map->models.size());
	result["placements"] = copies;
	result["unique_triangles"] = unique;
	result["placed_triangles"] = placed;
	result["batches"] = batches;
	result["unsaved"] = int64_t(history.size());
	result["strokes"] = Array(map->about.get("strokes", Array())).size();
	result["tool"] = operation();
	result["play_on_open"] = map->about.get("skirmish", false);
	result["battle"] = match.report();
	result["missing_kits"] = map->about.get("missing_kits", Array());
	if (map->ground) {
		result["ground"] = map->ground->get_cost();
	}
	return result;
}

void CommandWorldBuilder::refresh() {
	if (!title) {
		return;
	}
	if (match.active()) {
		title->set_text("  SKIRMISH    /    " + match.outcome() + "  ");
		counts->set_text(match.score());
		status->set_text(match.hint() + message + "  ");
		actions->set_text("  Click blue tank to select    A all    Right click attack-move    F recruit (30)    Space centre  ");
		shortcuts->set_text("  Capture gold depots for supplies    Destroy the red HQ    P or Esc returns to the editor  ");
		return;
	}
	actions->set_text(tool ? "  Drag to draw    Tab brush    [ ] size    - / + strength    Right drag orbit    Wheel zoom  "
						   : "  Click select    Shift+click add    Tab model    Right click move    R rotate    Del remove  ");
	shortcuts->set_text("  O Objects    T Terrain    B Biomes    D Roads    F Fly    P Play    G Startup    Z Undo    S Save    Esc Cancel    Space View  ");
	const Dictionary stats = report();
	const Array missing = stats["missing_kits"];
	title->set_text(vformat("  WORLD BUILDER    /    %s    /    %s    /    Opens in %s  ", folder.get_file(), map->about.get("detail", "preview"),
							bool(stats["play_on_open"]) ? "Play" : "Editor"));
	counts->set_text(vformat("  %d models    %d placed    %d batches    %d unique   %d placed tris  ", stats["models"], stats["placements"],
							 stats["batches"], stats["unique_triangles"], stats["placed_triangles"]));
	marker->hide();
	String note = "Make a world named main to begin";
	if (map->ground) {
		note = map->incomplete && !map->pending ? "Incomplete model data" : "Building...";
		if (ready()) {
			auto *model = map->find(brush);
			note = model ? brush.trim_prefix("world_").replace("_", " ") : String("Terrain only");
			if (model && selected >= 0 && selected < int(model->places.size())) {
				const Transform3D &at = model->places[selected];
				const Vector3 size = model->mesh->get_aabb().size;
				const float radius = std::max(1.0f, std::max(size.x, size.z) * at.basis.get_scale().x * 0.7f);
				marker->set_scale(Vector3(radius, 1, radius));
				marker->set_position(at.origin + Vector3(0, 0.28, 0));
				marker->set_visible(header->is_visible());
				note += vformat("   /   x %.1f   z %.1f", at.origin.x, at.origin.z);
			}
			if (tool) {
				note = operation().capitalize() +
					   (tool == 3 ? vformat("    |    %.0f m wide", road_width * 2) : vformat("    |    %.0f m radius", radius));
				if (tool == 1 && shape < 2)
					note += vformat("    |    %.1f m strength", strength);
			}
			if (!history.empty()) {
				note += "    |    unsaved";
			}
			if (!missing.is_empty()) {
				note += vformat("    |    %d missing kits", missing.size());
			}
		}
	}
	status->set_text("  " + note + "    " + message + "  ");
}

void CommandWorldBuilder::update_camera() {
	Vector3 target(focus.x, std::max(0.0, map->height(focus)) + 1.5, focus.y);
	Vector3 eye = target + Vector3(std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)) * distance;
	eye.y = std::max(double(eye.y), map->height(Vector2(eye.x, eye.z)) + 1.8);
	camera->set_position(eye);
	camera->look_at(target);
}

void CommandWorldBuilder::frame(int preset) {
	if (!map || map->touring || !map->ground || preset < 0 || preset > 2) {
		return;
	}
	view = preset;
	focus = Vector2();
	camera->set_fov(42);
	const Array point = map->about.get("focus", Array());
	if (view != 0 && point.size() == 2) {
		focus = Vector2(double(point[0]), double(point[1]));
	}
	yaw = view == 0 ? 0.64 : std::atan2(double(focus.x), double(focus.y));
	pitch = view == 0 ? 0.92 : view == 1 ? 0.62 : 0.20;
	distance = view == 0 ? map->side * 1.74 : view == 1 ? 85 : 32;
	update_camera();
}

// First crossing of the displayed terrain, including the water surface.
bool CommandWorldBuilder::hit(const Vector2 &screen, Vector2 &at) const {
	const Vector3 origin = camera->project_ray_origin(screen), ray = camera->project_ray_normal(screen);
	const double half = map->side / 2;
	for (double t = 0; t < camera->get_far(); t += 0.5) {
		const Vector3 p = origin + ray * t;
		if (std::abs(p.x) > half || std::abs(p.z) > half) {
			continue;
		}
		at = Vector2(p.x, p.z);
		if (p.y <= std::max(0.0, map->height(at))) {
			return true;
		}
	}
	return false;
}

void CommandWorldBuilder::select(const Vector2 &at) {
	selected = -1;
	double best = 1;
	for (const auto &[name, model] : map->models) {
		const Vector3 size = model.mesh->get_aabb().size;
		for (int i = 0; i < int(model.places.size()); ++i) {
			const Transform3D &p = model.places[i];
			const double radius = std::max(1.5, std::max(size.x, size.z) * p.basis.get_scale().x * 0.75);
			const double score = at.distance_to(Vector2(p.origin.x, p.origin.z)) / radius;
			if (score < best) {
				best = score;
				brush = name;
				selected = i;
			}
		}
	}
	focus = at;
	message = "";
	refresh();
}

void CommandWorldBuilder::record(Change::Action action) {
	auto *model = map->find(brush);
	history.push_back({brush, selected, model->places[selected], model->floats[selected], action});
	// A live regeneration must never silently replace unsaved edits.
	map->set_process(false);
	message = "";
}

static bool inside(Vector2 at, double side) {
	return at.is_finite() && std::max(std::abs(at.x), std::abs(at.y)) <= side / 2;
}

bool CommandWorldBuilder::place(const String &name, const Vector2 &at) {
	if (match.active() || !ready() || !inside(at, map->side)) {
		return false;
	}
	auto *model = map->find(name);
	if (!model) {
		return false;
	}
	brush = name;
	const Dictionary models = map->about["models"];
	const Dictionary about = models[name];
	const bool floating = about.get("floating", model->kind == "boat" || model->kind == "ship" || model->kind == "jetty");
	const double sink = about.get("sink", 0.0);
	selected = map->add(name, Transform3D(Basis(), Vector3(at.x, (floating ? 0 : map->height(at)) - sink, at.y)));
	model->floats.back() = floating;
	record(Change::ADD);
	refresh();
	return true;
}

bool CommandWorldBuilder::shift(const Vector2 &at, double turn) {
	if (match.active() || !ready() || selected < 0 || !inside(at, map->side) || !std::isfinite(turn)) {
		return false;
	}
	record(Change::MOVE);
	Transform3D moved = history.back().before;
	const auto old = moved.origin;
	const double rise = history.back().floating ? 0 : map->height(at) - map->height(Vector2(old.x, old.z));
	moved.origin = Vector3(at.x, old.y + rise, at.y);
	moved.basis = moved.basis.rotated(Vector3(0, 1, 0), turn);
	map->move(brush, selected, moved);
	refresh();
	return true;
}

bool CommandWorldBuilder::erase() {
	if (match.active() || !ready() || selected < 0) {
		return false;
	}
	record(Change::REMOVE);
	map->remove(brush, selected);
	selected = -1;
	refresh();
	return true;
}

bool CommandWorldBuilder::undo() {
	if (match.active() || history.empty() || map->touring) {
		return false;
	}
	const Change step = history.back();
	if (step.action == Change::LAUNCH) {
		map->about["skirmish"] = !bool(map->about.get("skirmish",false));
		history.pop_back();
		map->set_process(history.empty());
		message = "Startup restored";
		refresh();
		return true;
	}
	if (step.action == Change::LAND) {
		Array all = Array(map->about["strokes"]).duplicate();
		all.pop_back();
		if (!map->redraw(all))
			return false;
		history.pop_back();
		map->set_process(history.empty());
		message = "Stroke undone";
		update_camera();
		refresh();
		return true;
	}
	history.pop_back();
	brush = step.name;
	selected = step.index;
	auto *model = map->find(brush);
	if (step.action == Change::REMOVE) {
		model->places.insert(model->places.begin() + selected, step.before);
		model->floats.insert(model->floats.begin() + selected, step.floating);
		map->dress(*model);
	} else if (step.action == Change::MOVE) {
		map->move(brush, selected, step.before);
	} else {
		map->remove(brush, selected);
		selected = -1;
	}
	map->set_process(history.empty());
	message = "Undone";
	refresh();
	return true;
}

void CommandWorldBuilder::discard() {
	if (!history.empty()) {
		history.clear();
		selected = -1;
		// Disable edits and Play until the watcher has restored the saved land.
		map->opened = "";
		map->watch(folder);
		message = "Reloading";
		refresh();
	}
}

void CommandWorldBuilder::_unhandled_input(const Ref<InputEvent> &event) {
	if (map && map->touring) {
		const Ref<InputEventKey> key = event;
		if (key.is_valid() && key->is_pressed() && !key->is_echo() && (key->get_keycode() == KEY_F || key->get_keycode() == KEY_ESCAPE))
			stop_flight();
		return;
	}
	if (!ready()) {
		return;
	}
	const Ref<InputEventMouseMotion> motion = event;
	if (motion.is_valid() && motion->get_button_mask().has_flag(MouseButtonMask::MOUSE_BUTTON_MASK_MIDDLE)) {
		const Vector2 pan = -motion->get_relative().rotated(-yaw) * (distance / 650.);
		focus = (focus + pan).clamp(Vector2(-128, -128), Vector2(128, 128));
		update_camera();
		return;
	}
	if (motion.is_valid() &&
		motion->get_button_mask().has_flag(tool ? MouseButtonMask::MOUSE_BUTTON_MASK_RIGHT : MouseButtonMask::MOUSE_BUTTON_MASK_LEFT)) {
		yaw -= motion->get_relative().x * 0.006;
		pitch = std::clamp(pitch + motion->get_relative().y * 0.006, 0.06, 1.55);
		update_camera();
		return;
	}
	if (motion.is_valid() && tool) {
		Vector2 at;
		if (hit(motion->get_position(), at)) {
			if (!drag.is_empty() && drag.size() < 511 && at.distance_to(drag[drag.size() - 1]) >= (tool == 3 ? 1.0 : radius * 0.5))
				drag.push_back(at);
			preview(at);
		} else
			outline->hide();
		return;
	}
	const Ref<InputEventMouseButton> button = event;
	if (button.is_valid() && !button->is_pressed() && button->get_button_index() == MOUSE_BUTTON_LEFT && !drag.is_empty()) {
		Vector2 at;
		if (hit(button->get_position(), at) && at.distance_to(drag[drag.size() - 1]) > 0.5)
			drag.push_back(at);
		stroke(operation(), drag, tool == 3 ? road_width : radius, strength);
		drag.clear();
		outline->hide();
		return;
	}
	if (button.is_valid() && button->is_pressed()) {
		const auto key = button->get_button_index();
		if (key == MOUSE_BUTTON_WHEEL_UP || key == MOUSE_BUTTON_WHEEL_DOWN) {
			distance = std::clamp(distance * (key == MOUSE_BUTTON_WHEEL_UP ? 0.83 : 1.2), 4., 700.);
			update_camera();
		} else {
			Vector2 at;
			if (hit(button->get_position(), at)) {
				if (match.active()) {
					if (key == MOUSE_BUTTON_LEFT) {
						match.select(at);
						message = "";
					} else if (key == MOUSE_BUTTON_RIGHT) {
						message = orders(at) ? "   Order sent" : "   Select tanks and target dry land";
					}
				} else if (tool) {
					if (key == MOUSE_BUTTON_LEFT) {
						drag.clear();
						drag.push_back(at);
						preview(at);
					}
				} else if (key == MOUSE_BUTTON_RIGHT) {
					shift(at, 0);
				} else if (key == MOUSE_BUTTON_LEFT && button->is_shift_pressed()) {
					place(brush, at);
				} else if (key == MOUSE_BUTTON_LEFT) {
					select(at);
				}
			}
		}
		return;
	}
	const Ref<InputEventKey> press = event;
	if (press.is_null() || !press->is_pressed() || press->is_echo()) {
		return;
	}
	if (match.active()) {
		switch (press->get_keycode()) {
			case KEY_P:
			case KEY_ESCAPE:
				leave_match();
				break;
			case KEY_A:
				match.all();
				message = "";
				break;
			case KEY_F:
				message = recruit() ? "   Tank deployed" : "   Need 30 supplies and room";
				break;
			case KEY_SPACE:
				focus = match.centre();
				distance = match.distance();
				yaw = 0;
				pitch = 1.23;
				update_camera();
				break;
			default:
				break;
		}
		return;
	}
	switch (press->get_keycode()) {
		case KEY_O:
			choose(0);
			break;
		case KEY_F:
			flyover(12.);
			break;
		case KEY_G:
			map->about["skirmish"] = !bool(map->about.get("skirmish",false));
			history.push_back({brush, -1, Transform3D(), false, Change::LAUNCH});
			map->set_process(false);
			message = "Save to keep startup mode";
			refresh();
			break;
		case KEY_T:
			choose(1);
			break;
		case KEY_B:
			choose(2);
			break;
		case KEY_D:
			choose(3);
			break;
		case KEY_P:
			skirmish();
			break;
		case KEY_BRACKETLEFT:
		case KEY_BRACKETRIGHT: {
			double &value = tool == 3 ? road_width : radius;
			value = std::clamp(value + (press->get_keycode() == KEY_BRACKETLEFT ? -1.0 : 1.0), 1., 32.);
			refresh();
			break;
		}
		case KEY_MINUS:
		case KEY_EQUAL:
		case KEY_PLUS:
			strength = std::clamp(strength + (press->get_keycode() == KEY_MINUS ? -0.5 : 0.5), 0.5, 8.);
			refresh();
			break;
		case KEY_SPACE:
			frame((view + 1) % 3);
			break;
		case KEY_1:
			map->show_as("");
			break;
		case KEY_2:
			map->show_as("instance");
			break;
		case KEY_3:
			map->show_as("normal");
			break;
		case KEY_4:
			map->show_as("depth");
			break;
		case KEY_H:
			outline->hide();
			header->set_visible(!header->is_visible());
			footer->set_visible(header->is_visible());
			marker->set_visible(header->is_visible() && selected >= 0);
			break;
		case KEY_TAB: {
			if (tool) {
				int &kind = tool == 1 ? shape : biome;
				if (tool != 3)
					kind = (kind + (press->is_shift_pressed() ? 3 : 1)) % 4;
				refresh();
				break;
			}
			const auto names = map->things();
			if (!names.is_empty()) {
				brush = names[(names.find(brush) + (press->is_shift_pressed() ? names.size() - 1 : 1)) % names.size()];
				selected = -1;
				refresh();
			}
			break;
		}
		case KEY_R:
			if (selected >= 0) {
				const Vector3 at = map->find(brush)->places[selected].origin;
				shift(Vector2(at.x, at.z), Math::deg_to_rad(15.0));
			}
			break;
		case KEY_BACKSPACE:
		case KEY_DELETE:
			erase();
			break;
		case KEY_Z:
			undo();
			break;
		case KEY_S:
			commit();
			break;
		case KEY_ESCAPE:
			if (tool)
				choose(0);
			else
				discard();
			break;
		default:
			break;
	}
}

void CommandWorldBuilder::_bind_methods() {
	ClassDB::bind_method(D_METHOD("flyover", "seconds"), &CommandWorldBuilder::flyover, DEFVAL(12.0));
	ClassDB::bind_method(D_METHOD("stop_flight"), &CommandWorldBuilder::stop_flight);
	ClassDB::bind_method(D_METHOD("stroke", "kind", "points", "radius", "strength"), &CommandWorldBuilder::stroke, DEFVAL(2.0));
	ClassDB::bind_method(D_METHOD("skirmish"), &CommandWorldBuilder::skirmish);
	ClassDB::bind_method(D_METHOD("orders", "at"), &CommandWorldBuilder::orders);
	ClassDB::bind_method(D_METHOD("recruit"), &CommandWorldBuilder::recruit);
	ClassDB::bind_method(D_METHOD("leave_match"), &CommandWorldBuilder::leave_match);
	ClassDB::bind_method(D_METHOD("open_world", "name"), &CommandWorldBuilder::open_world);
	ClassDB::bind_method(D_METHOD("frame", "preset"), &CommandWorldBuilder::frame);
	ClassDB::bind_method(D_METHOD("report"), &CommandWorldBuilder::report);
	ClassDB::bind_method(D_METHOD("place", "name", "at"), &CommandWorldBuilder::place);
	ClassDB::bind_method(D_METHOD("shift", "at", "turn"), &CommandWorldBuilder::shift);
	ClassDB::bind_method(D_METHOD("erase"), &CommandWorldBuilder::erase);
	ClassDB::bind_method(D_METHOD("undo"), &CommandWorldBuilder::undo);
	ClassDB::bind_method(D_METHOD("commit"), &CommandWorldBuilder::commit);
}

bool CommandWorldBuilder::open_world(const String &name) {
	if (match.active() || !map || map->touring || !history.empty() || name.is_empty() || !name.is_valid_filename() || name.begins_with(".")) {
		return false;
	}
	const String next = String("res://worlds/").path_join(name);
	if (!FileAccess::file_exists(next.path_join("world.json"))) {
		return false;
	}
	folder = next;
	choose(0);
	auto_play = true;
	distance = 0;
	selected = -1;
	brush = "";
	map->watch(folder);
	refresh();
	return true;
}

extern "C" int32_t command_world_commit(const char *folder, const char *source, const char *edits);

bool CommandWorldBuilder::commit() {
	if (match.active() || !ready() || history.empty()) {
		return false;
	}
	Dictionary edits, geometry;
	if (bool(map->about.get("skirmish", false)) && !CommandWorldMatch::connected(map->metres)) {
		message = "No route between bases. G switches to editor startup.";
		refresh();
		return false;
	}
	edits["skirmish"] = map->about.get("skirmish", false);
	const Dictionary stats = report();
	for (const char *key : {"models", "placements", "unique_triangles", "placed_triangles"}) {
		geometry[key] = stats[key];
	}
	edits["geometry"] = geometry;
	edits["places"] = map->placements();
	if (map->about.has("strokes")) {
		for (const char *key : {"strokes", "low", "high", "water"})
			edits[key] = map->about[key];
	}
	Array changes;
	for (const auto &edit : history) {
		if (edit.action == Change::LAND || edit.action == Change::LAUNCH)
			continue;
		Array entry;
		entry.push_back(edit.name);
		entry.push_back(edit.index);
		entry.push_back(edit.action == Change::ADD ? "add" : edit.action == Change::REMOVE ? "remove" : "move");
		changes.push_back(entry);
	}
	edits["changes"] = changes;
	const String path = ProjectSettings::get_singleton()->globalize_path(folder);
	const int result = command_world_commit(path.utf8().get_data(), map->manifest_text.utf8().get_data(),
											JSON::stringify(edits, "", true, true).utf8().get_data());
	if (result <= 0) {
		message = result < 0 ? "Changed on disk. Esc reloads." : "Could not save. Check the lock and folder.";
		refresh();
		return false;
	}
	history.clear();
	// Reload through the watcher so the next edit is always based on the bytes
	// actually displayed, even if another editor saves just after publication.
	map->world_made = -1;
	auto_play = false;
	map->set_process(true);
	map->_process(1.0);
	message = result == 1 ? "Saved" : "Saved. Reopen to refresh.";
	refresh();
	return true;
}

String CommandWorldBuilder::operation() const {
	static const char *shapes[] = {"raise", "lower", "level", "smooth"};
	static const char *kinds[] = {"meadow", "sand", "rock", "snow"};
	if (tool == 1)
		return shapes[shape];
	if (tool == 2)
		return kinds[biome];
	return tool == 3 ? "road" : "objects";
}

void CommandWorldBuilder::choose(int mode) {
	tool = mode;
	selected = -1;
	message = "";
	drag.clear();
	outline->hide();
	refresh();
}

bool CommandWorldBuilder::stroke(const String &kind, const PackedVector2Array &points, double size, double power) {
	if (!ready() || match.active() || points.is_empty() || points.size() > 512 || !std::isfinite(size) || !std::isfinite(power))
		return false;
	Array path;
	for (const Vector2 &p : points) {
		if (!inside(p, map->side))
			return false;
		path.append(Array::make(double(p.x), double(p.y)));
	}
	Array strokes = Array(map->about.get("strokes", Array())).duplicate();
	strokes.append(Array::make(kind, size, power, path));
	if (!map->redraw(strokes)) {
		message = kind == "road" ? "Draw at least one metre. Check stroke limits." : "Cannot apply stroke. Check size or edit budget.";
		refresh();
		return false;
	}
	history.push_back({brush, -1, Transform3D(), false, Change::LAND});
	map->set_process(false);
	selected = -1;
	message = "";
	update_camera();
	refresh();
	return true;
}

// The footprint follows the terrain. Submit one action on release, including
// an entire curved road, so drawing speed does not change undo granularity.
void CommandWorldBuilder::preview(const Vector2 &at) {
	if (!header->is_visible())
		return;
	const double r = tool == 3 ? road_width : radius;
	PackedVector3Array points;
	auto vertex = [&](Vector2 p) { return Vector3(p.x, std::max(0., map->height(p)) + 0.25, p.y); };
	for (int i = 0; i <= 64; ++i) {
		double angle = 6.283185307179586 * i / 64;
		points.push_back(vertex(at + Vector2(std::cos(angle), std::sin(angle)) * r));
	}
	Ref<ArrayMesh> lines;
	lines.instantiate();
	auto add = [&](PackedVector3Array &path) {
		Array a;
		a.resize(Mesh::ARRAY_MAX);
		a[Mesh::ARRAY_VERTEX] = path;
		lines->add_surface_from_arrays(Mesh::PRIMITIVE_LINE_STRIP, a);
	};
	add(points);
	if (!drag.is_empty()) {
		points.clear();
		for (const auto &p : drag)
			points.push_back(vertex(p));
		points.push_back(vertex(at));
		add(points);
	}
	if (outline->get_material_override().is_null()) {
		Ref<StandardMaterial3D> paint;
		paint.instantiate();
		paint->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
		paint->set_flag(BaseMaterial3D::FLAG_DISABLE_DEPTH_TEST, true);
		paint->set_albedo(Color(1, 0.85, 0.32));
		outline->set_material_override(paint);
	}
	outline->set_mesh(lines);
	outline->show();
}

bool CommandWorldBuilder::flyover(double seconds) {
	if (!ready() || match.active() || !drag.is_empty() || !std::isfinite(seconds) || seconds < 0.1 || seconds > 600)
		return false;
	// The current camera target is the subject. World Builder keeps edits local
	// until the rail releases the ground and restores the lens and transform.
	const Vector3 centre(focus.x, std::max(0., map->height(focus)) + 2., focus.y);
	look->set_position(centre);
	const double radius = std::clamp(distance * 0.66, 32., std::max(32., map->side * 0.54));
	PackedVector4Array keys;
	for (int i = 0; i <= 12; ++i) {
		const double t = i / 12., angle = yaw + 4.4 * t;
		const double arc = 1. - 0.38 * std::sin(3.141592653589793 * t);
		const Vector2 p = focus + Vector2(std::sin(angle), std::cos(angle)) * (radius * arc);
		const Vector3 eye = to_global(Vector3(p.x, centre.y + (0.22 + 0.54 * t) * radius, p.y));
		keys.push_back(Vector4(eye.x, eye.y, eye.z, 48. + 10. * t));
	}
	if (!bool(rail->call("fly", camera, keys, seconds, look, map->ground, Variant(), 16.)))
		return false;
	map->touring = true;
	flight_hud = header->is_visible();
	map->set_process(false);
	marker->hide();
	outline->hide();
	footer->hide();
	header->hide();
	return true;
}

void CommandWorldBuilder::stop_flight() {
	if (!map || !map->touring)
		return;
	map->touring = false;
	rail->call("stop");
	map->set_process(history.empty());
	header->set_visible(flight_hud);
	footer->set_visible(flight_hud);
	refresh();
}

bool CommandWorldBuilder::skirmish() {
	if (!ready() || match.active() || map->side != 256)
		return false;
	choose(0);
	map->show_as("");
	if (!match.start(map, map->metres)) {
		message = "Need two dry bases with a traversable route. Grade the ground and retry.";
		refresh();
		return false;
	}
	map->set_process(false);
	map->corridor = match.lane();
	for (auto &[_, model] : map->models)
		map->dress(model);
	header->show();
	footer->show();
	focus = match.centre();
	distance = match.distance();
	yaw = 0;
	pitch = 1.23;
	update_camera();
	set_process(true);
	refresh();
	return true;
}

bool CommandWorldBuilder::orders(const Vector2 &at) {
	if (!match.active() || !inside(at, map->side) || map->height(at) < 0)
		return false;
	return match.order(at);
}

bool CommandWorldBuilder::recruit() {
	return match.recruit();
}

void CommandWorldBuilder::_process(double delta) {
	if (!match.active())
		return;
	match.advance(delta);
	refresh();
}

void CommandWorldBuilder::leave_match() {
	if (!match.active())
		return;
	match.end();
	map->corridor.clear();
	for (auto &[_, model] : map->models)
		map->dress(model);
	set_process(false);
	map->set_process(history.empty());
	frame(0);
	message = "Back in editor";
	refresh();
}
