#pragma once
#include "world_resolution.h"
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/sub_viewport.hpp>
#include <godot_cpp/classes/window.hpp>

namespace world_resolution {
inline constexpr char DRAWING_SCALE[] = "_command_drawing_scale";
inline constexpr char DRAWING_TRIAL[] = "_command_drawing_trial";
inline constexpr char APPLIED[] = "command_game_directional_shadows";

// Graphics.apply registers a match only after it has set its viewport,
// environment and global atlas. A subviewport claims only its own picture.
inline bool applied_view(godot::Viewport *view) {
	if (!view->is_inside_tree()) {
		return false;
	}
	auto *tree = view->get_tree();
	auto *first = tree->get_first_node_in_group(APPLIED);
	if (!first || first->get_viewport() == view) {
		return first != nullptr;
	}
	if (tree->get_node_count_in_group(APPLIED) > 1) {
		auto nodes = tree->get_nodes_in_group(APPLIED);
		for (int i = 0; i < nodes.size(); ++i) {
			auto *node = godot::Object::cast_to<godot::Node>(nodes[i]);
			if (node && node->get_viewport() == view) {
				return true;
			}
		}
	}
	return false;
}

inline bool measuring(godot::Viewport *view) {
	return view->has_meta("_command_size_measurement") || view->has_meta(DRAWING_TRIAL);
}

// An upscaler can be released or moved without erasing the old slot ID.
inline bool live_slot(godot::Viewport *view) {
	const int64_t id = view->get_meta("_command_size_slot", 0);
	auto *slot = id ? godot::ObjectDB::get_instance(id) : nullptr;
	return slot && godot::RenderingServer::get_singleton()->is_connected("frame_pre_draw", godot::Callable(slot, "frame")) &&
			slot->has_method("_of") && static_cast<godot::Object *>(slot->call("_of")) == view;
}

inline bool drawing_owns(godot::Viewport *view, bool superseded) {
	if (!view->has_meta(DRAWING_SCALE)) {
		return false;
	}
	const godot::Vector3 state = view->get_meta(DRAWING_SCALE);
	if (superseded || view->get_scaling_3d_scale() != state.y || view->get_scaling_3d_mode() != int(state.z)) {
		view->remove_meta(DRAWING_SCALE);
		return false;
	}
	return true;
}

bool restore_steady(godot::Viewport *view, godot::Viewport::Scaling3DMode mode, float scale);

inline godot::Vector2i output(godot::Viewport *view) {
	if (auto *window = godot::Object::cast_to<godot::Window>(view)) {
		return window->get_size();
	}
	if (auto *sub = godot::Object::cast_to<godot::SubViewport>(view)) {
		return sub->get_size();
	}
	return {};
}

inline godot::String shader_tier() {
	auto *os = godot::OS::get_singleton();
	godot::String tier = os->get_environment("COMMAND_SHADER_TIER");
	if (tier.is_empty()) {
		tier = os->get_environment("GODOT_COMMAND_QUALITY");
	}
	return tier;
}

inline bool vulkan() {
	return godot::RenderingServer::get_singleton()->get_current_rendering_driver_name() == "vulkan";
}

inline bool pi_vulkan() {
	return pi_route(vulkan(), shader_tier().utf8().get_data());
}

inline Floor active_floor() {
	return floor_for(vulkan(), shader_tier().utf8().get_data());
}

inline bool fixed_root(godot::Viewport *view) {
	if (!view->is_inside_tree() || view != view->get_tree()->get_root()) {
		return false;
	}
	auto *os = godot::OS::get_singleton();
	const godot::String pin = os->get_environment("PI_FIXED_SCALE");
	return pin.is_valid_float() && fixed_run(pi_vulkan(), pin.to_float(), os->get_environment("COMMAND_HDR") == "1");
}

inline bool client_size(godot::Viewport *view) {
	return view->has_meta("_command_size_measurement") || applied_view(view) || live_slot(view) || fixed_root(view);
}
} // namespace world_resolution
