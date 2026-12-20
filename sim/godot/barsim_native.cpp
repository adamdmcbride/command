// BAR native simulation, Godot binding. Follows Recoil's rules (GPL v2 or later).
#include "barsim_native.h"
#include "barsim_skirmish_ai.h"
#include "barsim_row_write.h"
#ifdef BARSIM_RECOIL_WATCH
#include "barsim_recoil_watch.h"
#endif

#include "barsim/command_units.h"
#include "barsim/json.h"
#include "barsim/data_file.h"
#include "barsim/net_orders.h"
#include "barsim_lua/multiplied_defs.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/defs.hpp>
#include <godot_cpp/variant/char_string.hpp>

namespace godot {

namespace {

Dictionary vec3_dict(const barsim::Vec3& v) {
	Dictionary d;
	d["x"] = double(v.x);
	d["y"] = double(v.y);
	d["z"] = double(v.z);
	return d;
}

PackedInt32Array ints(const std::vector<int32_t>& from) {
	PackedInt32Array to;
	to.resize(int64_t(from.size()));
	std::copy(from.begin(), from.end(), to.ptrw());
	return to;
}

bool read_file(const std::string& path, std::string& out) {
	return barsim::ReadDataFile(path, out);
}

constexpr size_t MAX_PENDING_EVENTS = 8192;

}  // namespace

void BarSimNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("load_defs_json", "text"), &BarSimNative::load_defs_json);
	ClassDB::bind_method(D_METHOD("init_flat", "mapx", "mapy", "height"), &BarSimNative::init_flat);
	ClassDB::bind_method(D_METHOD("init_heights", "mapx", "mapy", "corners"), &BarSimNative::init_heights);
	ClassDB::bind_method(D_METHOD("init_smf", "smf", "override_heights", "min_height", "max_height"), &BarSimNative::init_smf);
	ClassDB::bind_method(D_METHOD("set_water_damage", "damage"), &BarSimNative::set_water_damage);
	ClassDB::bind_method(D_METHOD("set_terrain_type", "index", "tank", "kbot", "hover", "ship"), &BarSimNative::set_terrain_type);
	ClassDB::bind_method(D_METHOD("set_type_map", "types"), &BarSimNative::set_type_map);
	ClassDB::bind_method(D_METHOD("last_error"), &BarSimNative::last_error);
	ClassDB::bind_method(D_METHOD("is_ready"), &BarSimNative::is_ready);
	ClassDB::bind_method(D_METHOD("create_unit", "unit_def_id", "team", "x", "z", "heading"), &BarSimNative::create_unit);
	ClassDB::bind_method(D_METHOD("destroy_unit", "unit_id"), &BarSimNative::destroy_unit);
	ClassDB::bind_method(D_METHOD("kill_unit", "unit_id"), &BarSimNative::kill_unit);
	ClassDB::bind_method(D_METHOD("give_order", "unit_id", "command_id", "params", "options"), &BarSimNative::give_order);
	ClassDB::bind_method(D_METHOD("fair_ai_add", "team", "options"), &BarSimNative::fair_ai_add);
	ClassDB::bind_method(D_METHOD("fair_ai_stats", "team"), &BarSimNative::fair_ai_stats);
	ClassDB::bind_method(D_METHOD("step", "frames"), &BarSimNative::step);
	ClassDB::bind_method(D_METHOD("begin_step"), &BarSimNative::begin_step);
	ClassDB::bind_method(D_METHOD("begin_steps", "frames", "hashed", "whole"), &BarSimNative::begin_steps);
	ClassDB::bind_method(D_METHOD("begin_step_hashed"), &BarSimNative::begin_step_hashed);
	ClassDB::bind_method(D_METHOD("begin_hash"), &BarSimNative::begin_hash);
	ClassDB::bind_method(D_METHOD("thread_hash", "frame"), &BarSimNative::thread_hash);
	ClassDB::bind_method(D_METHOD("end_step"), &BarSimNative::end_step);
	ClassDB::bind_method(D_METHOD("is_stepping"), &BarSimNative::is_stepping);
	ClassDB::bind_method(D_METHOD("step_thread_stats"), &BarSimNative::step_thread_stats);
	ClassDB::bind_method(D_METHOD("frame"), &BarSimNative::frame);
	ClassDB::bind_method(D_METHOD("unit_count"), &BarSimNative::unit_count);
	ClassDB::bind_method(D_METHOD("state_hash"), &BarSimNative::state_hash);
	ClassDB::bind_method(D_METHOD("load_feature_defs_json", "text"), &BarSimNative::load_feature_defs_json);
	ClassDB::bind_method(D_METHOD("create_feature", "def_name", "x", "z", "heading", "requested_id", "team"), &BarSimNative::create_feature);
	ClassDB::bind_method(D_METHOD("create_feature_above", "def_name", "x", "z", "height_above_ground", "heading", "requested_id", "team"), &BarSimNative::create_feature_above);
	ClassDB::bind_method(D_METHOD("finalize_pathing"), &BarSimNative::finalize_pathing);
	ClassDB::bind_method(D_METHOD("queued_path_updates"), &BarSimNative::queued_path_updates);
	ClassDB::bind_method(D_METHOD("set_gravity", "gravity"), &BarSimNative::set_gravity);
	ClassDB::bind_method(D_METHOD("set_max_metal", "max_metal"), &BarSimNative::set_max_metal);
	ClassDB::bind_method(D_METHOD("feature_def_geothermal", "def_name"), &BarSimNative::feature_def_geothermal);
	ClassDB::bind_method(D_METHOD("feature_blocking_state", "feature_id"), &BarSimNative::feature_blocking_state);
	ClassDB::bind_method(D_METHOD("destroy_feature", "feature_id"), &BarSimNative::destroy_feature);
	ClassDB::bind_method(D_METHOD("set_feature_blocking", "feature_id", "blocking", "collidable"), &BarSimNative::set_feature_blocking);
	ClassDB::bind_method(D_METHOD("feature_count"), &BarSimNative::feature_count);
	ClassDB::bind_method(D_METHOD("feature_revision"), &BarSimNative::feature_revision);
	ClassDB::bind_method(D_METHOD("features"), &BarSimNative::features);
	ClassDB::bind_method(D_METHOD("units"), &BarSimNative::units);
	ClassDB::bind_method(D_METHOD("unit", "unit_id"), &BarSimNative::unit);
	ClassDB::bind_method(D_METHOD("set_ally_team", "team", "ally_team"), &BarSimNative::set_ally_team);
	ClassDB::bind_method(D_METHOD("set_metal_map", "amounts"), &BarSimNative::set_metal_map);
	ClassDB::bind_method(D_METHOD("set_extractor_radius", "radius"), &BarSimNative::set_extractor_radius);
	ClassDB::bind_method(D_METHOD("set_tidal", "strength"), &BarSimNative::set_tidal);
	ClassDB::bind_method(D_METHOD("set_wind", "min_strength", "max_strength"), &BarSimNative::set_wind);
	ClassDB::bind_method(D_METHOD("set_team_resource", "team", "what", "value"), &BarSimNative::set_team_resource);
	ClassDB::bind_method(D_METHOD("team_ids"), &BarSimNative::team_ids);
	ClassDB::bind_method(D_METHOD("team_resources", "team"), &BarSimNative::team_resources);
	ClassDB::bind_method(D_METHOD("set_presentation_looks", "looks"), &BarSimNative::set_presentation_looks);
	ClassDB::bind_method(D_METHOD("projectile_rows", "ally_team"), &BarSimNative::projectile_rows);
	ClassDB::bind_method(D_METHOD("projectile_frame", "ally_team", "trail_period"), &BarSimNative::projectile_frame);
	ClassDB::bind_method(D_METHOD("bind_piece", "projectile_id", "node", "scale", "center"), &BarSimNative::bind_piece);
	ClassDB::bind_method(D_METHOD("leave_piece", "projectile_id"), &BarSimNative::leave_piece);
	ClassDB::bind_method(D_METHOD("place_pieces", "frames_ahead"), &BarSimNative::place_pieces);
	ClassDB::bind_method(D_METHOD("made_effects", "rows"), &BarSimNative::made_effects);
	ClassDB::bind_method(D_METHOD("effect_rows", "ally_team", "sequence"), &BarSimNative::effect_rows);
	ClassDB::bind_method(D_METHOD("team_stats", "team"), &BarSimNative::team_stats);
	ClassDB::bind_method(D_METHOD("unit_economy", "unit_id"), &BarSimNative::unit_economy);
	ClassDB::bind_method(D_METHOD("unit_is_building", "unit_id"), &BarSimNative::unit_is_building);
	ClassDB::bind_method(D_METHOD("wind_strength"), &BarSimNative::wind_strength);
	ClassDB::bind_method(D_METHOD("unit_queue", "unit_id", "limit"), &BarSimNative::unit_queue);
	ClassDB::bind_method(D_METHOD("unit_queue_tags", "unit_id", "limit"), &BarSimNative::unit_queue_tags);
	ClassDB::bind_method(D_METHOD("load_script_library", "dir"), &BarSimNative::load_script_library);
	ClassDB::bind_method(D_METHOD("set_unit_id_pool", "seed", "draws_before"), &BarSimNative::set_unit_id_pool);
	ClassDB::bind_method(D_METHOD("set_bar_gadgets", "names"), &BarSimNative::set_bar_gadgets);
	ClassDB::bind_method(D_METHOD("take_unit_events"), &BarSimNative::take_unit_events);
	ClassDB::bind_method(D_METHOD("unit_builder", "unit_id"), &BarSimNative::unit_builder);
	ClassDB::bind_method(D_METHOD("seen_unit", "unit_id"), &BarSimNative::seen_unit);
	ClassDB::bind_method(D_METHOD("seen_builder", "unit_id"), &BarSimNative::seen_builder);
	ClassDB::bind_method(D_METHOD("seen_factory", "unit_id"), &BarSimNative::seen_factory);
	ClassDB::bind_method(D_METHOD("seen_orders", "unit_id", "limit"), &BarSimNative::seen_orders);
	ClassDB::bind_method(D_METHOD("seen_result"), &BarSimNative::seen_result);
	ClassDB::bind_method(D_METHOD("seen_command_descs_revision"), &BarSimNative::seen_command_descs_revision);
	ClassDB::bind_method(D_METHOD("unit_factory", "unit_id"), &BarSimNative::unit_factory);
	ClassDB::bind_method(D_METHOD("test_build_square", "unit_def_id", "x", "z", "facing", "ally_team"), &BarSimNative::test_build_square, DEFVAL(-1));
	ClassDB::bind_method(D_METHOD("take_changed_height_tiles", "tile_size", "ally_team"), &BarSimNative::take_changed_height_tiles, DEFVAL(-1));
	ClassDB::bind_method(D_METHOD("unit_piece_pose", "unit_id", "known_hash"), &BarSimNative::unit_piece_pose);
	ClassDB::bind_method(D_METHOD("load_combat_defs_json", "text"), &BarSimNative::load_combat_defs_json);
	ClassDB::bind_method(D_METHOD("set_map_hardness", "map_hardness", "terrain_type_hardness"), &BarSimNative::set_map_hardness);
	ClassDB::bind_method(D_METHOD("set_synced_random_seed", "seed"), &BarSimNative::set_synced_random_seed);
	ClassDB::bind_method(D_METHOD("set_group_paths", "on"), &BarSimNative::set_group_paths);
	ClassDB::bind_method(D_METHOD("set_direct_control_allowed", "on"), &BarSimNative::set_direct_control_allowed);
	ClassDB::bind_method(D_METHOD("unit_direct_controller", "unit_id"), &BarSimNative::unit_direct_controller);
	ClassDB::bind_method(D_METHOD("synced_random_position"), &BarSimNative::synced_random_position);
	ClassDB::bind_method(D_METHOD("set_wind_vector", "x", "z"), &BarSimNative::set_wind_vector);
	ClassDB::bind_method(D_METHOD("set_unit_paralyze_damage", "unit_id", "value"), &BarSimNative::set_unit_paralyze_damage);
	ClassDB::bind_method(D_METHOD("start_unit_spawned", "unit_id", "paralyze_damage"), &BarSimNative::start_unit_spawned);
	ClassDB::bind_method(D_METHOD("lua_start", "config"), &BarSimNative::lua_start);
	ClassDB::bind_method(D_METHOD("lua_run_gaia"), &BarSimNative::lua_run_gaia);
	ClassDB::bind_method(D_METHOD("start_position", "player", "team", "ready", "x", "z"), &BarSimNative::start_position);
	ClassDB::bind_method(D_METHOD("lua_active"), &BarSimNative::lua_active);
	ClassDB::bind_method(D_METHOD("lua_errors"), &BarSimNative::lua_errors);
	ClassDB::bind_method(D_METHOD("lua_api_gaps"), &BarSimNative::lua_api_gaps);
	ClassDB::bind_method(D_METHOD("take_lua_effects"), &BarSimNative::take_lua_effects);
	ClassDB::bind_method(D_METHOD("nano_emitters"), &BarSimNative::nano_emitters);
	ClassDB::bind_method(D_METHOD("lua_eval", "code"), &BarSimNative::lua_eval);
	ClassDB::bind_method(D_METHOD("lua_read", "code"), &BarSimNative::lua_read);
	ClassDB::bind_method(D_METHOD("lua_read_unsynced", "code"), &BarSimNative::lua_read_unsynced);
	ClassDB::bind_method(D_METHOD("lua_weapon_effects", "vfs_dir", "lua_defs_dir"), &BarSimNative::lua_weapon_effects);
	ClassDB::bind_method(D_METHOD("projectiles", "ally_team"), &BarSimNative::projectiles, DEFVAL(-1));
	ClassDB::bind_method(D_METHOD("take_combat_events"), &BarSimNative::take_combat_events);
	ClassDB::bind_method(D_METHOD("weapon_def", "engine_id"), &BarSimNative::weapon_def);
	ClassDB::bind_method(D_METHOD("game_result"), &BarSimNative::game_result);
	ClassDB::bind_method(D_METHOD("unit_weapons", "unit_id"), &BarSimNative::unit_weapons);
	ClassDB::bind_method(D_METHOD("send_lua_rules_msg", "message"), &BarSimNative::send_lua_rules_msg);
	ClassDB::bind_method(D_METHOD("take_ai_messages"), &BarSimNative::take_ai_messages);
	ClassDB::bind_method(D_METHOD("finish_ai_catch_up"), &BarSimNative::finish_ai_catch_up);
	ClassDB::bind_method(D_METHOD("replay_ai_message", "bytes"), &BarSimNative::replay_ai_message);
	ClassDB::bind_method(D_METHOD("set_map_damage", "enabled"), &BarSimNative::set_map_damage);
#ifdef BARSIM_AI_HOST
	ClassDB::bind_method(D_METHOD("skirmish_ai_start", "config"), &BarSimNative::skirmish_ai_start);
	ClassDB::bind_method(D_METHOD("take_skirmish_ai_packets"), &BarSimNative::take_skirmish_ai_packets);
	ClassDB::bind_method(D_METHOD("apply_skirmish_ai_packet", "text"), &BarSimNative::apply_skirmish_ai_packet);
	ClassDB::bind_method(D_METHOD("skirmish_ai_status"), &BarSimNative::skirmish_ai_status);
	ClassDB::bind_method(D_METHOD("skirmish_ai_stop"), &BarSimNative::skirmish_ai_stop);
#endif
	ClassDB::bind_method(D_METHOD("runs_local_ai"), &BarSimNative::runs_local_ai);
	ClassDB::bind_method(D_METHOD("unit_command_descs", "unit_id"), &BarSimNative::unit_command_descs);
	ClassDB::bind_method(D_METHOD("command_descs_revision"), &BarSimNative::command_descs_revision);
	ClassDB::bind_method(D_METHOD("share_resources", "from_team", "to_team", "metal", "energy"), &BarSimNative::share_resources);
	ClassDB::bind_method(D_METHOD("give_unit", "unit_id", "to_team"), &BarSimNative::give_unit);
	ClassDB::bind_method(D_METHOD("resign"), &BarSimNative::resign);
	ClassDB::bind_method(D_METHOD("take", "team"), &BarSimNative::take);
	ClassDB::bind_method(D_METHOD("set_share_level", "team", "metal_level", "energy_level"), &BarSimNative::set_share_level);
	ClassDB::bind_method(D_METHOD("lua_def_effects", "vfs_dir", "lua_defs_dir"), &BarSimNative::lua_def_effects);
	ClassDB::bind_method(D_METHOD("add_unit_damage", "unit_id", "damage", "attacker_id"), &BarSimNative::add_unit_damage);
	ClassDB::bind_method(D_METHOD("set_unit_health", "unit_id", "health"), &BarSimNative::set_unit_health);
	ClassDB::bind_method(D_METHOD("enable_los", "sensor_defs_json", "num_ally_teams"), &BarSimNative::enable_los);
	ClassDB::bind_method(D_METHOD("los_enabled"), &BarSimNative::los_enabled);
	ClassDB::bind_method(D_METHOD("set_global_los", "ally_team", "on"), &BarSimNative::set_global_los);
	ClassDB::bind_method(D_METHOD("los_grid_info"), &BarSimNative::los_grid_info);
	ClassDB::bind_method(D_METHOD("los_grid_revision", "ally_team"), &BarSimNative::los_grid_revision);
	ClassDB::bind_method(D_METHOD("los_grid_rgba", "ally_team"), &BarSimNative::los_grid_rgba);
	ClassDB::bind_method(D_METHOD("mix_bytes", "from", "to", "amount"), &BarSimNative::mix_bytes);
	ClassDB::bind_method(D_METHOD("is_pos_in_los", "x", "y", "z", "ally_team"), &BarSimNative::is_pos_in_los);
	ClassDB::bind_method(D_METHOD("is_pos_in_air_los", "x", "y", "z", "ally_team"), &BarSimNative::is_pos_in_air_los);
	ClassDB::bind_method(D_METHOD("unit_visibility", "unit_id", "ally_team"), &BarSimNative::unit_visibility);
	ClassDB::bind_method(D_METHOD("take_los_events"), &BarSimNative::take_los_events);
	ClassDB::bind_method(D_METHOD("known_units", "ally_team"), &BarSimNative::known_units);
	ClassDB::bind_method(D_METHOD("ghosts"), &BarSimNative::ghosts);
	ClassDB::bind_method(D_METHOD("unit_stockpile", "unit_id"), &BarSimNative::unit_stockpile);
	ClassDB::bind_method(D_METHOD("bind_unit_rig", "unit_id", "pivots", "meshes"), &BarSimNative::bind_unit_rig);
	ClassDB::bind_method(D_METHOD("bind_unit_body", "unit_id", "node", "model_root"), &BarSimNative::bind_unit_body);
	ClassDB::bind_method(D_METHOD("set_unit_batches", "unit_id", "batch_of_piece", "mesh_transforms", "root"), &BarSimNative::set_unit_batches);
	ClassDB::bind_method(D_METHOD("cull_unit_rigs", "frustum"), &BarSimNative::cull_unit_rigs);
	ClassDB::bind_method(D_METHOD("watch_unit_rigs", "views"), &BarSimNative::watch_unit_rigs);
	ClassDB::bind_method(D_METHOD("set_rig_detail", "detail"), &BarSimNative::set_rig_detail);
	ClassDB::bind_method(D_METHOD("set_rig_motion", "motion"), &BarSimNative::set_rig_motion);
	ClassDB::bind_method(D_METHOD("rig_motion_stats"), &BarSimNative::rig_motion_stats);
	ClassDB::bind_method(D_METHOD("set_rig_animation", "animation"), &BarSimNative::set_rig_animation);
	ClassDB::bind_method(D_METHOD("rig_animation_stats"), &BarSimNative::rig_animation_stats);
	ClassDB::bind_method(D_METHOD("set_unit_extent", "unit_id", "extent"), &BarSimNative::set_unit_extent);
	ClassDB::bind_method(D_METHOD("set_unit_damage", "unit_id", "damage"), &BarSimNative::set_unit_damage);
	ClassDB::bind_method(D_METHOD("set_unit_icons", "unit_ids", "pixels"), &BarSimNative::set_unit_icons);
	ClassDB::bind_method(D_METHOD("side_marks", "unit_ids", "buffer", "stride", "camera", "lens", "screen", "least"), &BarSimNative::side_marks);
	ClassDB::bind_method(D_METHOD("place_unit_icons", "unit_ids", "buffer", "stride", "lift"), &BarSimNative::place_unit_icons);
	ClassDB::bind_method(D_METHOD("rig_detail_counts"), &BarSimNative::rig_detail_counts);
	ClassDB::bind_method(D_METHOD("set_rig_threads", "threads"), &BarSimNative::set_rig_threads);
	ClassDB::bind_method(D_METHOD("set_unit_skin", "unit_id", "skins", "slot_of_piece", "mesh_transforms", "root", "color", "damage"), &BarSimNative::set_unit_skin);
	ClassDB::bind_method(D_METHOD("set_unit_shadow", "unit_id", "decal", "reach"), &BarSimNative::set_unit_shadow);
	ClassDB::bind_method(D_METHOD("unit_shadows"), &BarSimNative::unit_shadows);
	ClassDB::bind_method(D_METHOD("unit_skin_block", "unit_id"), &BarSimNative::unit_skin_block);
	ClassDB::bind_method(D_METHOD("take_unit_skins"), &BarSimNative::take_unit_skins);
	ClassDB::bind_method(D_METHOD("put_ray_pieces", "rows", "all"), &BarSimNative::put_ray_pieces);
	ClassDB::bind_static_method("BarSimNative", D_METHOD("file_metadata", "path"), &BarSimNative::file_metadata);
	ClassDB::bind_static_method("BarSimNative", D_METHOD("read_data_file", "path"), &BarSimNative::read_data_file);
	ClassDB::bind_static_method("BarSimNative", D_METHOD("make_multiplied_defs", "spec"), &BarSimNative::make_multiplied_defs);
	ClassDB::bind_method(D_METHOD("take_unit_batches"), &BarSimNative::take_unit_batches);
	ClassDB::bind_method(D_METHOD("sync_unit_nodes", "unit_id"), &BarSimNative::sync_unit_nodes);
	ClassDB::bind_method(D_METHOD("unit_orders", "unit_id", "limit"), &BarSimNative::unit_orders);
	ClassDB::bind_method(D_METHOD("self_destructing"), &BarSimNative::self_destructing);
	ClassDB::bind_method(D_METHOD("stunned_units"), &BarSimNative::stunned_units);
	ClassDB::bind_method(D_METHOD("unit_jets"), &BarSimNative::unit_jets);
	ClassDB::bind_method(D_METHOD("set_unit_light_defs", "units"), &BarSimNative::set_unit_light_defs);
	ClassDB::bind_method(D_METHOD("unit_lamps", "now_frames"), &BarSimNative::unit_lamps);
	ClassDB::bind_method(D_METHOD("unit_lights_near", "at", "most", "now_frames"), &BarSimNative::unit_lights_near);
	ClassDB::bind_method(D_METHOD("set_unit_airjet_defs", "airjets"), &BarSimNative::set_unit_airjet_defs);
	ClassDB::bind_method(D_METHOD("set_unit_heat_defs", "distortions"), &BarSimNative::set_unit_heat_defs);
	ClassDB::bind_method(D_METHOD("unit_heat"), &BarSimNative::unit_heat);
	ClassDB::bind_method(D_METHOD("take_script_fx"), &BarSimNative::take_script_fx);
	ClassDB::bind_method(D_METHOD("take_tree_burns"), &BarSimNative::take_tree_burns);
	ClassDB::bind_method(D_METHOD("unit_piece_point", "unit_id", "piece", "off"), &BarSimNative::unit_piece_point);
	ClassDB::bind_method(D_METHOD("known_units_anew", "ally_team"), &BarSimNative::known_units_anew);
	ClassDB::bind_method(D_METHOD("take_unit_shadows"), &BarSimNative::take_unit_shadows);
	ClassDB::bind_method(D_METHOD("unit_rig_touches"), &BarSimNative::unit_rig_touches);
	ClassDB::bind_method(D_METHOD("box_rows", "nodes", "sizes"), &BarSimNative::box_rows);
	ClassDB::bind_method(D_METHOD("mark_rows", "nodes", "custom", "room"), &BarSimNative::mark_rows);
	ClassDB::bind_static_method("BarSimNative", D_METHOD("ray_ground", "heights", "width", "depth", "bounds", "origin", "ray", "near_t", "far_t", "step"), &BarSimNative::ray_ground);
	ClassDB::bind_method(D_METHOD("unit_nodes_by_ray", "from", "way", "spread", "margin"), &BarSimNative::unit_nodes_by_ray);
	ClassDB::bind_method(D_METHOD("unit_nodes_near", "x", "z", "reach"), &BarSimNative::unit_nodes_near);
	ClassDB::bind_method(D_METHOD("grass_feet", "ids", "units", "camera", "limit"), &BarSimNative::grass_feet);
	ClassDB::bind_method(D_METHOD("unit_movers", "frame", "every", "slow", "fast", "near", "camera"), &BarSimNative::unit_movers);
	ClassDB::bind_static_method("BarSimNative", D_METHOD("draw_quads", "canvas_item", "atlas", "rects", "colors"), &BarSimNative::draw_quads);
	ClassDB::bind_method(D_METHOD("unit_map_quads", "options"), &BarSimNative::unit_map_quads);
	ClassDB::bind_method(D_METHOD("unit_sides"), &BarSimNative::unit_sides);
	ClassDB::bind_method(D_METHOD("unit_icon_rows", "in_sight", "table", "colors", "lift", "width", "capacity"), &BarSimNative::unit_icon_rows);
	ClassDB::bind_method(D_METHOD("own_rows", "team"), &BarSimNative::own_rows);
	ClassDB::bind_method(D_METHOD("verify_published"), &BarSimNative::verify_published);
	ClassDB::bind_method(D_METHOD("spoil_published", "what"), &BarSimNative::spoil_published);
	ClassDB::bind_method(D_METHOD("unit_changes"), &BarSimNative::unit_changes);
	ClassDB::bind_method(D_METHOD("feature_changes", "all"), &BarSimNative::feature_changes);
	ClassDB::bind_method(D_METHOD("unbind_unit_rig", "unit_id"), &BarSimNative::unbind_unit_rig);
	ClassDB::bind_method(D_METHOD("clear_unit_rigs"), &BarSimNative::clear_unit_rigs);
	ClassDB::bind_method(D_METHOD("sample_unit_rigs", "frustum", "camera", "far_distance", "far_interval"), &BarSimNative::sample_unit_rigs);
	ClassDB::bind_method(D_METHOD("apply_unit_rigs", "alpha"), &BarSimNative::apply_unit_rigs);
	ClassDB::bind_method(D_METHOD("unit_def_id", "name"), &BarSimNative::unit_def_id);
	ClassDB::bind_method(D_METHOD("unit_def", "unit_def_id"), &BarSimNative::unit_def);
	ClassDB::bind_method(D_METHOD("unit_def_count"), &BarSimNative::unit_def_count);
	ClassDB::bind_method(D_METHOD("ground_height", "x", "z"), &BarSimNative::ground_height);
	ClassDB::bind_method(D_METHOD("ground_ring", "center", "radius", "segments", "lift"), &BarSimNative::ground_ring);
	ClassDB::bind_method(D_METHOD("map_info"), &BarSimNative::map_info);
}

bool BarSimNative::load_defs_json(const String& text) {
	const CharString utf8 = text.utf8();
	barsim::DefTable defs;
	if (!defs.LoadJsonText(std::string_view(utf8.get_data(), size_t(utf8.length())), error_)) return false;
	defs_ = std::move(defs);
	barsim::GiveCommandUnits(defs_);
	defs_loaded_ = true;
	error_.clear();
	return true;
}

bool BarSimNative::start(barsim::Map map) {
	if (!defs_loaded_) {
		error_ = "load_defs_json must succeed before init";
		return false;
	}
	map.waterDamage = water_damage_;
	if (gravity_ >= 0.0f) map.gravity = gravity_;
	map.terrainTypes = terrain_types_;
	if (type_map_.size() > 0) {
		if (size_t(type_map_.size()) != map.typeMap.size()) {
			error_ = "type map size does not match (mapx/2)*(mapy/2)";
			return false;
		}
		std::memcpy(map.typeMap.data(), type_map_.ptr(), map.typeMap.size());
	}
	auto sim = std::make_unique<barsim::Sim>();
	barsim::DefTable defs = defs_;   // the sim owns its own copy
	if (!sim->Init(std::move(map), std::move(defs), error_)) return false;
	// Equal results on any number; BARSIM_THREADS says another one (1: all on the step's own thread).
	const char* number = std::getenv("BARSIM_THREADS");
	const int asked = number != nullptr ? std::atoi(number) : 0;
	sim->SetThreads(asked > 0 ? std::min(asked, 16) : barsim::StepThreadsFor(barsim::FastCores()));
	if (script_library_ != nullptr) sim->SetScriptLibrary(script_library_);
	reset_match_view();
	sim_ = std::move(sim);
	fair_ais_.clear();               // (the match before's; its sim is gone)
	events_.clear();
	unit_generations_.clear();
	gadgets_.ResetMatch();
	frame_gadgets_.ResetMatch();
	spawn_drop_.Clear();
	height_shadow_ = sim_->GetMap().corner;
	apply_gadgets();
	error_.clear();
	return true;
}

void BarSimNative::reset_match_view() {
	skirmish_.reset();               // (its listener fronts the Lua host's)
	ai_packets_.clear();
	ai_packets_deliver_ = true;
	ai_packets_catch_up_ = false;
	lua_host_.reset();               // the host of the match before, if any
	lua_game_started_ = false;
	lua_preloaded_ = false;
	ai_controller_ = false;
	ai_catch_up_ = false;
	ai_deliver_ = true;
	ai_messages_.clear();
	seed_set_ = false;
	combat_events_.clear();
	fx_events_.clear();
	fx_rows_.clear();
	fx_made_.clear();
	made_ = {};
	effects_ally_ = -2;
	fx_last_shot_.clear();
	los_events_.clear();
	units_ = {};
	flight_ = {};
	seen_.clear();
	seen_next_.clear();
	unit_rows_.clear();
	rows_ = Array();
	rows_contacts_ = Array();
	own_rows_.clear();
	ghost_rows_ = Array();
	ghost_rows_known_ = false;
	rigs_.clear();
	rigs_changed_ = true;
	rig_batches_.clear();
	rig_sample_frame_ = -1;
	rows_index_ = Dictionary();
	ground_untold_known_ = false;
	features_ = {};
	features_told_.clear();
	features_fresh_ = false;
}

#ifdef BARSIM_RECOIL_WATCH
bool BarSimNative::watch_adopt(barsim::Sim* sim, BarRecoilWatch* watch) {
	if (sim == nullptr || watch == nullptr) return false;
	ahead_.Settle();
	reset_match_view();
	sim_.borrow(sim);
	watch_ = watch;
	events_.clear();
	unit_generations_.clear();
	height_shadow_ = sim_->GetMap().corner;
	error_.clear();
	return true;
}

void BarSimNative::watch_release() {
	ahead_.Settle();
	if (watch_ == nullptr) return;
	watch_ = nullptr;
	reset_match_view();
	sim_.reset();
}
#else
bool BarSimNative::watch_adopt(barsim::Sim*, BarRecoilWatch*) { return false; }
void BarSimNative::watch_release() {}
#endif

// The same loading as LoadScriptLibrary in sim/tools/barsim_run.cpp.
bool BarSimNative::load_script_library(const String& dir) {
	if (!defs_loaded_ || sim_) {
		error_ = "load_script_library goes after load_defs_json and before init";
		return false;
	}
	const CharString utf8 = dir.utf8();
	const std::string base(utf8.get_data(), size_t(utf8.length()));
	auto library = std::make_shared<barsim::ScriptLibrary>();
	std::string text;
	if (!read_file(base + "/model_pieces.json", text)) { error_ = "cannot read " + base + "/model_pieces.json"; return false; }
	if (!library->LoadModelsJsonText(text, error_)) return false;
	for (const barsim::UnitDef& ud : defs_.unitDefs) {
		const std::string key = barsim::ScriptLibrary::ScriptKey(ud.scriptName);
		if (key.size() < 4 || key.compare(key.size() - 4, 4, ".cob") != 0 || library->FindCobFile(key) != nullptr) continue;
		std::string bytes;
		if (!read_file(base + "/" + key, bytes)) continue;   // not shipped: the unit gets a null script, as in Recoil
		if (!library->AddCobFile(key, bytes, error_)) return false;
	}
	// which .cob scripts BAR replaces with a Lua script (stand-ins in the core)
	if (read_file(base + "/scripts_index.json", text) && !library->LoadScriptsIndexJsonText(text, error_)) return false;
	script_library_ = std::move(library);
	error_.clear();
	return true;
}

Variant BarSimNative::read_data_file(const String& path) {
	const CharString utf8 = path.utf8();
	std::string bytes;
	if (!barsim::ReadDataFile(std::string(utf8.get_data(), size_t(utf8.length())), bytes)) return Variant();
	PackedByteArray out;
	out.resize(int64_t(bytes.size()));
	if (!bytes.empty()) std::memcpy(out.ptrw(), bytes.data(), bytes.size());
	return out;
}

bool BarSimNative::set_unit_id_pool(int64_t seed, int64_t draws_before) {
	if (!sim_ || seed < 0 || draws_before < 0 || draws_before > 0x7fffffff) return false;
	return sim_->SetUnitIdPool(uint64_t(seed), uint32_t(draws_before));
}

bool BarSimNative::set_bar_gadgets(const PackedStringArray& names) {
	barsim::BarGadgets chosen;
	barsim::BarFrameGadgets chosenFrame;
	for (int64_t i = 0; i < names.size(); ++i) {
		const CharString utf8 = names[i].utf8();
		const std::string_view name(utf8.get_data(), size_t(utf8.length()));
		// the ones inside a frame (barsim/command_frame_gadgets.h), as the runner's "barGadgets"
		if (name == "map_geofix" || name == "unit_preaim" || name == "unit_continuous_aim" || name == "unit_dgun_behaviour") { chosenFrame.Enable(name); continue; }
		if (!chosen.Enable(name)) return false;
	}
	gadgets_ = chosen;
	frame_gadgets_.Clear();   // (what they noted about the match stays)
	for (const char* name : {"map_geofix", "unit_preaim", "unit_continuous_aim", "unit_dgun_behaviour"}) {
		if (chosenFrame.Enabled(name)) frame_gadgets_.Enable(name);
	}
	apply_gadgets();
	return true;
}

// The gadget stand-ins of sim/tools/barsim_run.cpp ("barGadgets"): the same
// code, barsim/command_gadgets.h.
void BarSimNative::apply_gadgets() {
	if (!sim_) return;
	barsim::Sim::ConstructionCallins callins;
	gadgets_.Install(*sim_, callins);
	sim_->SetGameHooks(&frame_gadgets_);   // (the D-gun steps aside by itself while BAR's gadget runs)
	// the combat stand-ins (damage, death, hit volumes), as the runner
	barsim::Sim::CombatCallins combat;
	if (gadgets_.HasCombatCallins()) gadgets_.InstallCombat(*sim_, combat);
	sim_->SetCombatCallins(combat);
	if (lua_host_ != nullptr) {
		lua_host_->SetExtraCallins(callins);   // the gadgets' own stay; these are asked first
	} else {
		sim_->SetConstructionCallins(callins);
	}
}

void BarSimNative::collect_combat_events() {
	if (!sim_) return;
	for (barsim::CombatEvent& ev : sim_.quiet()->TakeCombatEvents()) {
		combat_events_.push_back(ev);
		if (fx_ != nullptr) fx_events_.push_back(ev);
	}
	if (fx_events_.size() > MAX_PENDING_EVENTS) fx_events_.erase(fx_events_.begin(), fx_events_.end() - MAX_PENDING_EVENTS);
	if (combat_events_.size() > MAX_PENDING_EVENTS) combat_events_.erase(combat_events_.begin(), combat_events_.end() - MAX_PENDING_EVENTS);
	if (!sim_.quiet()->LosEnabled()) return;
	for (const barsim::LosEvent& ev : sim_.quiet()->TakeLosEvents()) los_events_.push_back(ev);
	if (los_events_.size() > MAX_PENDING_EVENTS) los_events_.erase(los_events_.begin(), los_events_.end() - MAX_PENDING_EVENTS);
}

void BarSimNative::drain_events() {
	if (!sim_) return;
#ifdef BARSIM_RECOIL_WATCH
	if (watch_ != nullptr) {
		// (the runner takes the Sim's events, for its own stand-ins; these are copies)
		for (const barsim::Sim::UnitEvent& ev : watch_->TakeUnitEvents()) {
			if (ev.type == barsim::Sim::UnitEvent::Created && ev.id >= 0) {
				if (size_t(ev.id) >= unit_generations_.size()) unit_generations_.resize(size_t(ev.id) + 1, 0);
				++unit_generations_[size_t(ev.id)];
			}
			events_.push_back(ev);
		}
		if (events_.size() > MAX_PENDING_EVENTS) events_.erase(events_.begin(), events_.end() - MAX_PENDING_EVENTS);
		return;
	}
#endif
	for (const barsim::Sim::UnitEvent& ev : sim_.quiet()->TakeUnitEvents()) {
		gadgets_.OnUnitEvent(*sim_, ev);   // the stand-ins that act on events (mex yard, lab refund)
		if (ev.type == barsim::Sim::UnitEvent::Created && ev.id >= 0) {
			if (size_t(ev.id) >= unit_generations_.size()) unit_generations_.resize(size_t(ev.id) + 1, 0);
			++unit_generations_[size_t(ev.id)];
		}
		events_.push_back(ev);
	}
	if (events_.size() > MAX_PENDING_EVENTS) events_.erase(events_.begin(), events_.end() - MAX_PENDING_EVENTS);
}

Array BarSimNative::take_unit_events() {
	ahead_.Settle();                      // (the step writes what is read here)
	drain_events();
	Array rows;
	static const char* const names[3] = {"created", "destroyed", "finished"};
	for (const barsim::Sim::UnitEvent& ev : events_) {
		Dictionary row;
		row["type"] = String(names[ev.type <= barsim::Sim::UnitEvent::Finished ? ev.type : 0]);
		row["frame"] = ev.frame;
		row["unit_id"] = ev.id;
		row["unit_def_id"] = ev.defId;
		row["team_id"] = ev.team;
		row["position"] = vec3_dict(ev.pos);
		row["facing"] = ev.facing;
		row["builder_id"] = ev.builder;
		if (ev.type == barsim::Sim::UnitEvent::Destroyed) {
			row["attacker_id"] = ev.attacker;
			row["reclaimed"] = ev.reclaimed;
		}
		rows.push_back(row);
	}
	events_.clear();
	return rows;
}

Dictionary BarSimNative::unit_builder(int64_t unit_id) const {
	Dictionary d;
	const barsim::Unit* u = sim_ ? sim_->GetUnit(int(unit_id)) : nullptr;
	if (u == nullptr) return d;
	d["unit_id"] = u->id;
	d["is_builder"] = u->def->isBuilder;
	d["building_unit_id"] = u->builder.curBuild;
	d["reclaiming_unit_id"] = u->builder.curReclaimUnit;
	d["reclaiming_feature_id"] = u->builder.curReclaimFeature;
	d["terraforming"] = u->builder.terraforming;
	d["current_command_id"] = u->queue.empty() ? 0 : u->queue.front().id;
	barsim::CUnitScript* script = sim_.quiet()->UnitScript(int(unit_id));
	// "none": the sim has no script library; "cob": the unit's own compiled
	// script; "lua_stand_in": a Lua-scripted builder (sim/README.md); "null":
	// no usable script, such a builder never builds.
	// "lua": BAR's own Lua unit script (the Lua host's unit_script gadget).
	d["script"] = String(script == nullptr ? "none" : (script->IsCob() ? "cob" : (script->IsLua() ? "lua" : ((u->builder.arm != nullptr) ? "lua_stand_in" : "null"))));
	d["in_build_stance"] = script != nullptr && script->InBuildStance();
	// whether its yard is open (yardmap squares that block only while closed),
	// and whether it is kept off the blocking map until it is finished
	// (unit_factory_unblocking: a unit on a factory's pad)
	d["yard_open"] = u->yardOpen;
	d["off_blocking_map_until_finished"] = u->blockOnFinished;
	d["dead"] = u->isDead;
	d["move_state"] = u->moveState;      // 0 hold position, 1 manoeuvre, 2 roam
	return d;
}

Dictionary BarSimNative::unit_factory(int64_t unit_id) const {
	Dictionary d;
	const barsim::Unit* u = sim_ ? sim_->GetUnit(int(unit_id)) : nullptr;
	if (u == nullptr || !u->def->isFactory) return d;
	d["unit_id"] = u->id;
	d["repeat"] = sim_->GetUnitRepeat(u->id);
	const int building = sim_->GetUnitIsBuilding(u->id);
	const barsim::Unit* buildee = building >= 0 ? sim_->GetUnit(building) : nullptr;
	d["building_unit_id"] = buildee != nullptr ? building : -1;
	d["building_unit_def_id"] = buildee != nullptr ? buildee->def->id : 0;
	d["build_progress"] = buildee != nullptr ? double(buildee->buildProgress) : 0.0;
	d["yard_open"] = u->yardOpen;
	d["waiting"] = !u->queue.empty() && u->queue.front().id == barsim::CMD_WAIT;
	d["queue_size"] = int64_t(u->queue.size());
	std::vector<std::pair<int, int>> runs;
	sim_->GetRealBuildQueue(u->id, runs);
	Array build_queue;
	for (const auto& run : runs) {
		Array entry;
		entry.push_back(run.first);
		entry.push_back(run.second);
		build_queue.push_back(entry);
	}
	d["build_queue"] = build_queue;
	std::map<int, int> counted;
	sim_->GetFactoryCounts(u->id, counted);
	Dictionary counts;
	for (const auto& kv : counted) counts[kv.first] = kv.second;
	d["counts"] = counts;
	Array rally;
	if (const std::deque<barsim::Command>* orders = sim_->GetFactoryRallyOrders(u->id)) {
		for (const barsim::Command& order : *orders) {
			Dictionary row;
			PackedFloat32Array params;
			for (int i = 0; i < order.numParams; ++i) params.push_back(order.params[i]);
			row["command_id"] = order.id;
			row["options"] = int(order.options);
			row["params"] = params;
			rally.push_back(row);
		}
	}
	d["rally"] = rally;
	barsim::CUnitScript* script = sim_.quiet()->UnitScript(int(unit_id));
	d["script"] = String(script == nullptr ? "none" : (script->IsCob() ? (u->factory.luaOpenFrames > 0 ? "cob_lua_stand_in" : "cob") : (script->IsLua() ? "lua" : "null")));
	d["in_build_stance"] = script == nullptr || script->InBuildStance();
	return d;
}

namespace {

// What Sim::TestUnitBuildSquare brings up to date as it goes (AMoveType::
// UpdateGroundBlockMap on the mobile units near the site). The engine does that
// for its own tests only, not for a player who looks at a site (Game/GameHelper.cpp,
// "synced"): a question must not change the match, so it is put back.
class KeepGroundBlocks {
public:
	explicit KeepGroundBlocks(const barsim::Sim& sim) : sim_(sim) {
		for (const int id : sim.ActiveUnits()) {
			const barsim::Unit* u = sim.GetUnit(id);
			if (u != nullptr && u->IsMobile()) kept_.push_back({id, u->oldSlowUpdatePos, u->groundBlockPos, u->mapSquare, u->groundBlockSx, u->groundBlockSz, u->groundBlocking});
		}
	}
	~KeepGroundBlocks() {
		for (const Kept& k : kept_) {
			barsim::Unit* u = const_cast<barsim::Unit*>(sim_.GetUnit(k.id));
			u->oldSlowUpdatePos = k.old_pos; u->groundBlockPos = k.pos; u->mapSquare = k.square;
			u->groundBlockSx = k.sx; u->groundBlockSz = k.sz; u->groundBlocking = k.blocking;
		}
	}

private:
	struct Kept { int id; barsim::Vec3 old_pos, pos; int square, sx, sz; bool blocking; };
	const barsim::Sim& sim_;
	std::vector<Kept> kept_;
};

}  // namespace

Dictionary BarSimNative::test_build_square(int64_t unit_def_id, double x, double z, int64_t facing, int64_t ally_team) {
	Dictionary d;
	if (!sim_ || sim_->Defs().Find(int(unit_def_id)) == nullptr || facing < 0 || facing > 3) return d;
	const barsim::Vec3 pos = sim_->Pos2BuildPos(int(unit_def_id), float(x), float(z), int(facing));
	int feature_id = -1;
	const KeepGroundBlocks keep(*sim_);
	barsim::BuildSquareStatus status = sim_->TestUnitBuildSquare(int(unit_def_id), pos, int(facing), &feature_id);
	if (ally_team >= 0 && sim_->LosEnabled() && int(status) < 2) {
		// what it does not see must not show in the answer
		const barsim::UnitDef& ud = *sim_->Defs().Find(int(unit_def_id));
		const int sx = (facing & 1) ? ud.zsize : ud.xsize, sz = (facing & 1) ? ud.xsize : ud.zsize;
		const int x1 = int(pos.x / float(barsim::SQUARE_SIZE)) - (sx >> 1), z1 = int(pos.z / float(barsim::SQUARE_SIZE)) - (sz >> 1);
		for (int i = 0; i < sx * sz; ++i) {
			const int object = sim_->GroundBlocked(x1 + i % sx, z1 + i / sx);
			if (object >= 0 && object < barsim::RECOIL_MAX_UNITS && !unit_known(object, int(ally_team))) { status = barsim::BUILDSQUARE_OPEN; break; }
		}
	}
	d["position"] = vec3_dict(pos);
	d["status"] = int(status);
	d["feature_id"] = feature_id;
	return d;
}

Array BarSimNative::take_changed_height_tiles(int64_t tile_size, int64_t ally_team) {
	Array tiles;
	if (!sim_ || tile_size < 1 || tile_size > 64) return tiles;
	const barsim::Map& map = sim_.quiet()->GetMap();
	const std::vector<float>& corner = map.corner;
	if (height_shadow_.size() != corner.size()) {
		height_shadow_ = corner;
		return tiles;
	}
	if (ground_untold_known_ && !ground_untold_ && prepared_touches_ == ahead_.Touches()) return tiles;
	if (corner.empty() || std::memcmp(height_shadow_.data(), corner.data(), corner.size() * sizeof(float)) == 0) return tiles;
	const int width = map.mapx + 1, height = map.mapy + 1, ts = int(tile_size);
	const bool hide = ally_team >= 0 && sim_.quiet()->LosEnabled();
	for (int z1 = 0, tile_z = 0; z1 < height; z1 += ts, ++tile_z) {
		for (int x1 = 0, tile_x = 0; x1 < width; x1 += ts, ++tile_x) {
			const int tw = std::min(ts, width - x1), th = std::min(ts, height - z1);
			bool changed = false;
			for (int row = 0; row < th && !changed; ++row) {
				const size_t at = size_t(z1 + row) * size_t(width) + size_t(x1);
				changed = std::memcmp(&height_shadow_[at], &corner[at], size_t(tw) * sizeof(float)) != 0;
			}
			if (!changed) continue;
			if (hide) {
				// only the corners in sight take their new height; the rest stay pending
				changed = false;
				for (int row = 0; row < th; ++row) {
					for (int col = 0; col < tw; ++col) {
						const size_t at = size_t(z1 + row) * size_t(width) + size_t(x1 + col);
						if (height_shadow_[at] == corner[at]) continue;
						const float px = float(std::min(x1 + col, map.mapx - 1) * barsim::SQUARE_SIZE), pz = float(std::min(z1 + row, map.mapy - 1) * barsim::SQUARE_SIZE);
						if (!sim_.quiet()->IsPosInLos(barsim::Vec3(px, corner[at], pz), int(ally_team))) continue;
						height_shadow_[at] = corner[at];
						changed = true;
					}
				}
				if (!changed) continue;
			}
			PackedFloat32Array samples;
			samples.resize(int64_t(tw) * th);
			for (int row = 0; row < th; ++row) {
				const size_t at = size_t(z1 + row) * size_t(width) + size_t(x1);
				if (!hide) std::memcpy(&height_shadow_[at], &corner[at], size_t(tw) * sizeof(float));
				std::memcpy(samples.ptrw() + size_t(row) * size_t(tw), &height_shadow_[at], size_t(tw) * sizeof(float));
			}
			Dictionary tile;
			tile["tile_x"] = tile_x;
			tile["tile_z"] = tile_z;
			tile["x1"] = x1;
			tile["z1"] = z1;
			tile["width"] = tw;
			tile["height"] = th;
			tile["samples"] = samples;
			tiles.push_back(tile);
		}
	}
	return tiles;
}

bool BarSimNative::init_flat(int64_t mapx, int64_t mapy, double height) {
	if (mapx < 4 || mapy < 4 || mapx > 8192 || mapy > 8192 || (mapx & 1) || (mapy & 1)) {
		error_ = "map size must be even, between 4 and 8192 squares";
		return false;
	}
	return start(barsim::Map::Flat(int(mapx), int(mapy), float(height)));
}

bool BarSimNative::init_heights(int64_t mapx, int64_t mapy, const PackedFloat32Array& corners) {
	if (mapx < 4 || mapy < 4 || mapx > 8192 || mapy > 8192) {
		error_ = "map size must be between 4 and 8192 squares";
		return false;
	}
	std::vector<float> values(size_t(corners.size()));
	if (!values.empty()) std::memcpy(values.data(), corners.ptr(), values.size() * sizeof(float));
	barsim::Map map;
	if (!barsim::Map::FromCorners(int(mapx), int(mapy), std::move(values), map, error_)) return false;
	return start(std::move(map));
}

bool BarSimNative::init_smf(const PackedByteArray& smf, bool override_heights, double min_height, double max_height) {
	const float lo = float(min_height), hi = float(max_height);
	barsim::Map map;
	if (!barsim::Map::FromSMF(smf.ptr(), size_t(smf.size()), override_heights ? &lo : nullptr, override_heights ? &hi : nullptr, map, error_)) return false;
	return start(std::move(map));
}

void BarSimNative::set_water_damage(double damage) { water_damage_ = float(damage); }

void BarSimNative::set_gravity(double gravity) { gravity_ = float(gravity); }

void BarSimNative::set_terrain_type(int64_t index, double tank, double kbot, double hover, double ship) {
	if (index < 0 || index >= 256) return;
	barsim::TerrainType& tt = terrain_types_[size_t(index)];
	tt.tankSpeed = float(tank);
	tt.kbotSpeed = float(kbot);
	tt.hoverSpeed = float(hover);
	tt.shipSpeed = float(ship);
}

void BarSimNative::set_type_map(const PackedByteArray& types) { type_map_ = types; }

String BarSimNative::last_error() const { return String::utf8(error_.c_str()); }

bool BarSimNative::is_ready() const { return sim_.held(); }

int64_t BarSimNative::create_unit(int64_t unit_def_id, int64_t team, double x, double z, int64_t heading) {
	if (!sim_) { error_ = "sim not initialised"; return -1; }
	if (heading < -32768 || heading > 32767) { error_ = "heading out of range"; return -1; }
	const int id = sim_->CreateUnit(int(unit_def_id), int(team), float(x), float(z), int16_t(heading), &error_);
	drain_events();                    // counts the new unit's generation at once
	return id;
}

bool BarSimNative::destroy_unit(int64_t unit_id) {
	return sim_ && sim_->DestroyUnit(int(unit_id));
}

bool BarSimNative::kill_unit(int64_t unit_id) {
	return sim_ && sim_->KillUnit(int(unit_id), false, true);
}

// AI-FAIR: the same as barsim_run's "fairAI" (sim/tools/barsim_run.cpp)
bool BarSimNative::fair_ai_add(int64_t team, const Dictionary& options) {
	if (!sim_ || watch_ != nullptr) { error_ = "fair_ai_add needs a sim of its own"; return false; }
	if (sim_->Frame() >= 0) { error_ = "fair_ai_add goes before the first step"; return false; }
	barsim::FairAISettings settings;
	if (!barsim::FairAISettings::ForLevel(std::string(String(options.get("level", "easy")).utf8().get_data()), settings)) { error_ = "fair_ai_add: unknown level"; return false; }
	settings.gaiaTeam = int(options.get("gaia_team", -1));
	settings.factoryKind = String(options.get("factory", "bot")) == "vehicle" ? 1 : 0;
	fair_ais_.push_back(std::make_unique<barsim::FairAI>(int(team), settings));
	sim_->AddComputerPlayer(fair_ais_.back().get());
	return true;
}

Dictionary BarSimNative::fair_ai_stats(int64_t team) const {
	Dictionary d;
	for (const auto& ai : fair_ais_) {
		if (ai->TeamId() != int(team)) continue;
		const barsim::FairAI::Counters& c = ai->Stats();
		d["ready"] = ai->Ready();
		d["thinks"] = c.thinks;
		d["build_orders"] = c.buildOrders;
		d["produce_orders"] = c.produceOrders;
		d["attack_orders"] = c.attackOrders;
		d["scout_orders"] = c.scoutOrders;
		d["groups_launched"] = c.groupsLaunched;
		d["refused_orders"] = c.refusedOrders;
		d["about"] = String::utf8(ai->Describe().c_str());
	}
	return d;
}

bool BarSimNative::give_order(int64_t unit_id, int64_t command_id, const PackedFloat32Array& params, int64_t options) {
	if (!sim_ || watch_ != nullptr) return false;   // (a spectator of a watched match orders nothing)
	if (params.size() > 8 || options < 0 || options > 255) return false;
	barsim::Command c;
	c.id = int(command_id);
	c.options = uint8_t(options);
	c.numParams = int(params.size());
	for (int i = 0; i < c.numParams; ++i) c.params[i] = params[i];
	return sim_->GiveOrder(int(unit_id), c);
}

void BarSimNative::step(int64_t frames) {
	if (!sim_ || watch_ != nullptr) return;     // (a watched match is stepped by its runner)
	drain_events();                    // units created since the last step
	for (int64_t i = 0; i < frames; ++i) {
		// as sim/tools/barsim_run.cpp: gadget:GameFrame of the frame about to be
		// simulated for the stand-ins, then (once) Recoil's match start for Lua
		gadgets_.GameFrame(*sim_, sim_->Frame() + 1);
		spawn_drop_.BeforeFrame(*sim_, sim_->Frame() + 1);   // (game_initial_spawn's warp-in, as the runner)
		gadgets_.CombatGameFrame(*sim_, sim_->Frame() + 1);
		if (lua_host_ != nullptr && !lua_game_started_) {
			lua_game_started_ = true;
			lua_game_preload();
			lua_host_->GameStart();
			drain_events();            // units BAR's own gadgets spawned (a real start)
		}
		skirmish_take_packets();       // what native AIs ordered comes in before the frame
		sim_->Step();
		skirmish_after_frame();        // and they hear of it after (EVENT_UPDATE)
		if (ai_controller_) take_local_ai_messages();
		drain_events();                // the mex stand-in acts on the frame a unit finishes
		collect_combat_events();
	}
}

// As the runner's luaGameStart: only what GamePreload itself drew is dropped (the
// units' creation draws are on the stream already). Once, before GameStart: in a
// match whose players place their start (start_position) at the first of those.
void BarSimNative::lua_game_preload() {
	if (lua_host_ == nullptr || lua_preloaded_) return;
	lua_preloaded_ = true;
	const uint64_t seed = sim_->SyncedRandomSeed(), pos = sim_->SyncedRandomPosition();
	lua_host_->GamePreload();
	sim_->SetSyncedRandomSeed(seed, pos);
}

// NETMSG_STARTPOS in the pregame: the position on the ground (Recoil's client sends
// the ground's height), asked of the gadgets by the Lua host (LuaHost::StartPosition).
bool BarSimNative::start_position(int64_t player, int64_t team, int64_t ready, double x, double z) {
	ahead_.Settle();
	if (!sim_ || lua_host_ == nullptr || lua_game_started_ || watch_ != nullptr) return false;
	if (player < 0 || player > 255 || team < 0 || team > 255 || ready < 0 || ready > 4) return false;
	lua_game_preload();
	const float fx = float(x), fz = float(z);
	if (!(std::fabs(fx) < 1e6f) || !(std::fabs(fz) < 1e6f)) return false;
	if (!inside_start_polygon(int(team), fx, fz)) return false;
	const float y = sim_->GetMap().HeightReal(fx, fz);
	return lua_host_->StartPosition(int(player), int(team), int(ready), barsim::Vec3(fx, y, fz));
}

// A start box that is a polygon (lua_start's "start_polygons", STARTBOX-2): BAR's newer
// game_startbox_config holds a start to it (AllowStartPosition: GG.IsInsideStartbox,
// PolygonLib.PointInPolygon, the crossing number); the BAR the simulation runs knows only
// the polygon's bounds (the startrect), so the binding asks this first. True for a team
// whose ally team has none.
bool BarSimNative::inside_start_polygon(int team, float x, float z) const {
	int ally = -1;
	for (const barsim::lua::TeamSetup& t : lua_teams_) {
		if (t.team == team) ally = t.allyTeam;
	}
	const auto found = start_polygons_.find(ally);
	if (found == start_polygons_.end()) return true;
	const std::vector<double>& p = found->second;
	const size_t n = p.size() / 2;
	if (n < 3) return false;
	bool inside = false;
	for (size_t i = 0, j = n - 1; i < n; j = i++) {
		const double xi = p[2 * i], zi = p[2 * i + 1], xj = p[2 * j], zj = p[2 * j + 1];
		if ((zi > z) != (zj > z) && x < xj + (z - zj) * (xi - xj) / (zi - zj)) inside = !inside;
	}
	return inside;
}

// The unsynced AI's Lua messages of the frame just simulated (STAI thinks in
// LuaRules' unsynced half and orders through Spring.SendLuaRulesMsg): heard by
// the gadgets before the next frame, as Recoil delivers a player's message, and
// kept with that frame for the match record (take_ai_messages), which plays them
// again instead of running the AI. While a saved match catches up, the AI runs
// (so its own state is built again) but what it says is dropped: the record's
// messages drive the simulation up to where the save ends. From Codex's 04dc21744.
void BarSimNative::take_local_ai_messages() {
	for (std::string& message : lua_host_->TakeUnsyncedMessages()) {
		if (ai_catch_up_ || message.size() > MAX_AI_MESSAGE) continue;
		if (ai_deliver_) lua_host_->SendLuaRulesMsg(message, 0);
		ai_messages_.emplace_back(sim_->Frame(), std::move(message));
	}
}

BarSimNative::~BarSimNative() { ahead_.Settle(); }

void BarSimNative::begin_step() {
	if (!sim_ || watch_ != nullptr) return;
	keep_ground_view();
	keep_seen();
	ahead_frame_ = sim_->Frame() + 1;
	prepared_touches_ = ahead_.Touches();
	ahead_.Begin([this] {
		step(1);
		prepare_published();
		prepare_rigs();
	});
}

void BarSimNative::begin_step_hashed() {
	if (!sim_ || watch_ != nullptr) return;
	keep_ground_view();
	keep_seen();
	ahead_frame_ = sim_->Frame() + 1;
	prepared_touches_ = ahead_.Touches();
	ahead_.Begin([this] {
		step(1);
		prepare_published();
		prepare_rigs();
		keep_thread_hash();
	});
}

void BarSimNative::begin_steps(int64_t frames, bool hashed, bool whole) {
	if (!sim_ || watch_ != nullptr || frames <= 0) return;
	keep_ground_view();
	keep_seen();
	ahead_frame_ = sim_->Frame() + int(frames);
	prepared_touches_ = ahead_.Touches();
	ahead_.Begin([this, frames, hashed, whole] {
		int64_t done = 0;
		while (done < frames && (whole || done == 0 || !ahead_.Hurried())) {
			step(1);
			++done;
		}
		ahead_.CountSteps(uint64_t(done - 1));
		prepare_published();
		prepare_rigs();
		if (hashed && done == frames) keep_thread_hash();
	});
}

void BarSimNative::begin_hash() {
	if (!sim_) return;
	ahead_frame_ = sim_.quiet()->Frame();
	ahead_.Begin([this] { keep_thread_hash(); });
}

void BarSimNative::keep_thread_hash() {
	thread_hash_ = sim_.quiet()->StateHash();
	thread_hash_frame_ = sim_.quiet()->Frame();
}

// Of the state as the step left it: what is ordered on that frame comes after it.
String BarSimNative::thread_hash(int64_t frame) const {
	ahead_.Settle();
	if (!sim_ || thread_hash_frame_ != frame) return String();
	char buffer[17];
	std::snprintf(buffer, sizeof buffer, "%016llx", static_cast<unsigned long long>(thread_hash_));
	return String(buffer);
}

// (what was never told is not made: a match nobody draws asks for none of it)
void BarSimNative::prepare_published() {
	const std::vector<float>& corner = sim_.quiet()->GetMap().corner;
	const auto differs = [&](const std::vector<float>& from) { return from.size() != corner.size() || std::memcmp(from.data(), corner.data(), corner.size() * sizeof(float)) != 0; };
	ground_moved_ = differs(ground_view_);
	// (what is not in sight stays to be told, so it differs until it is)
	ground_untold_ = differs(height_shadow_);
	ground_untold_known_ = true;
	if (units_.told.ally_team >= -1) {
		barsim_godot::MakeUnits(*sim_.quiet(), units_.told.ally_team, unit_generations_, units_.told, units_.next);
		units_.fresh = true;
	}
	if (flight_.told.ally_team >= -1) {
		barsim_godot::MakeFlight(*sim_.quiet(), flight_.told.ally_team, flight_.next);
		flight_.fresh = true;
	}
	prepare_fx();
	prepare_seen();
	if (!features_told_.empty() && sim_.quiet()->FeatureRevision() != features_revision_) {
		barsim_godot::MakeFeatures(*sim_.quiet(), false, features_told_, features_);
		features_fresh_ = true;
	}
}

Variant BarSimNative::answer(const SeenKey& key) const {
	const int64_t id = key.second.first;
	switch (key.first) {
		case Ask::Unit: return unit(id);
		case Ask::Builder: return unit_builder(id);
		case Ask::Factory: return unit_factory(id);
		case Ask::Orders: return unit_orders(id, key.second.second);
		case Ask::Result: return game_result();
		case Ask::Revision: return command_descs_revision();
	}
	return Variant();
}

Variant BarSimNative::seen(const SeenKey& key) {
	if (ahead_.Busy()) {
		const auto found = seen_.find(key);
		if (found != seen_.end()) {
			found->second.asked = seen_begins_;
			return found->second.value;
		}
	}
	Seen& kept = seen_[key];
	kept.value = answer(key);            // (waits, if a step is under way)
	kept.asked = seen_begins_;
	return kept.value;
}

void BarSimNative::keep_seen() {
	++seen_begins_;
	// (what the step before left, unless somebody has been at it since)
	const bool holds = prepared_touches_ == ahead_.Touches();
	for (auto& made : seen_next_) {
		const auto found = seen_.find(made.first);
		if (found != seen_.end() && holds) found->second.value = std::move(made.second);
	}
	seen_next_.clear();
	for (auto it = seen_.begin(); it != seen_.end();) {
		if (it->second.asked + 90 < seen_begins_) {
			it = seen_.erase(it);
			continue;
		}
		if (!holds) it->second.value = answer(it->first);
		seen_next_.emplace_back(it->first, Variant());
		++it;
	}
}

void BarSimNative::prepare_seen() {
	for (auto& wanted : seen_next_) wanted.second = answer(wanted.first);
}

// (a copy: who asked may write in it)
Dictionary BarSimNative::seen_unit(int64_t id) { return Dictionary(seen({Ask::Unit, {id, 0}})).duplicate(); }
Dictionary BarSimNative::seen_builder(int64_t id) { return Dictionary(seen({Ask::Builder, {id, 0}})).duplicate(); }
Dictionary BarSimNative::seen_factory(int64_t id) { return Dictionary(seen({Ask::Factory, {id, 0}})).duplicate(); }
Array BarSimNative::seen_orders(int64_t id, int64_t limit) { return Array(seen({Ask::Orders, {id, limit}})).duplicate(); }
Dictionary BarSimNative::seen_result() { return Dictionary(seen({Ask::Result, {0, 0}})).duplicate(); }
int64_t BarSimNative::seen_command_descs_revision() { return int64_t(seen({Ask::Revision, {0, 0}})); }

void BarSimNative::take_units(int ally_team) {
	ahead_.Settle();
	const barsim::Sim& sim = *sim_.quiet();
	if (!units_.fresh || prepared_touches_ != ahead_.Touches() || units_.next.frame != sim.Frame() || units_.next.ally_team != ally_team) {
		barsim_godot::MakeUnits(sim, ally_team, unit_generations_, units_.told, units_.next);
		++remade_;
	} else {
		++prepared_;
		rig_reads_frame_ = sim.Frame();    // (the rigs' reads were made beside this and hold as it does)
	}
	units_.Take();
}

void BarSimNative::take_flight(int ally_team) {
	ahead_.Settle();
	barsim::Sim& sim = *sim_.quiet();
	if (!flight_.fresh || prepared_touches_ != ahead_.Touches() || flight_.next.frame != sim.Frame() || flight_.next.ally_team != ally_team)
		barsim_godot::MakeFlight(sim, ally_team, flight_.next);
	flight_.Take();
}

void BarSimNative::keep_ground_view() {
	const std::vector<float>& corner = sim_.quiet()->GetMap().corner;
	// (the step before has looked whether it moved the ground, and nobody has been at it since)
	if (ground_untold_known_ && !ground_moved_ && prepared_touches_ == ahead_.Touches() && ground_view_.size() == corner.size()) return;
	if (ground_view_.size() != corner.size() || std::memcmp(ground_view_.data(), corner.data(), corner.size() * sizeof(float)) != 0) ground_view_ = corner;
}

void BarSimNative::end_step() { ahead_.Settle(); }

bool BarSimNative::is_stepping() const { return ahead_.Busy(); }

Dictionary BarSimNative::step_thread_stats() const {
	ahead_.Settle();
	Dictionary d;
	d["steps"] = int64_t(ahead_.Steps());
	d["worked_usec"] = int64_t(ahead_.WorkedUsec());
	d["prepared"] = int64_t(prepared_);      // snapshots whose rows the step had compared
	d["remade"] = int64_t(remade_);          // and those made on the main thread
	d["waited_usec"] = int64_t(ahead_.WaitedUsec());
	return d;
}

// (a step under way is not waited for: it is always the one frame further; several are, if nobody asks for them before.
// Who must know exactly, an order's frame, waits first: end_step)
int64_t BarSimNative::frame() const {
	if (ahead_.Busy() && ahead_frame_ >= 0) return ahead_frame_;
	return sim_ ? sim_->Frame() : -1;
}

int64_t BarSimNative::unit_count() const { return sim_ ? int64_t(sim_->UnitCount()) : 0; }

String BarSimNative::state_hash() const {
	if (!sim_) return String();
	char buffer[17];
	std::snprintf(buffer, sizeof buffer, "%016llx", static_cast<unsigned long long>(sim_->StateHash()));
	return String(buffer);
}

// The rows' keys as ready-made Variants: making a String of each literal for
// every unit and frame costs more than filling the row.
struct BarSimNative::RowKeys {
	Variant unit_id = String("unit_id");
	Variant unit_def_id = String("unit_def_id");
	Variant team_id = String("team_id");
	Variant position = String("position");
	Variant velocity = String("velocity");
	Variant heading = String("heading");
	Variant heading_radians = String("heading_radians");
	Variant health = String("health");
	Variant max_health = String("max_health");
	Variant build_progress = String("build_progress");
	Variant speed = String("speed");
	Variant queue_size = String("queue_size");
	Variant moving = String("moving");
	Variant ally_team_id = String("ally_team_id");
	Variant activated = String("activated");
	Variant being_built = String("being_built");
	Variant repeat = String("repeat");
	Variant waiting = String("waiting");
	Variant paralyze_damage = String("paralyze_damage");
	Variant stunned = String("stunned");
	Variant is_dead = String("is_dead");
	Variant self_d_countdown = String("self_d_countdown");
	Variant fire_state = String("fire_state");
	Variant move_state = String("move_state");
	Variant experience = String("experience");
	Variant neutral = String("neutral");
	Variant front = String("front"), right = String("right"), up = String("up");
	Variant is_air = String("is_air"), crashing = String("crashing"), landed = String("landed"), autoland = String("autoland");
	Variant transporter_id = String("transporter_id"), in_void = String("in_void"), carrying = String("carrying");
	Variant x = String("x"), y = String("y"), z = String("z");
	Variant visibility = String("visibility"), flags = String("flags"), enemy = String("enemy"), cloaked = String("cloaked"), los = String("los"), radar = String("radar");
	Array flags_los, flags_radar;          // shared by the rows (the wire's "flags")
	RowKeys() {
		flags_los.push_back(String("in_los"));
		flags_radar.push_back(String("in_radar"));
	}
};

const BarSimNative::RowKeys& BarSimNative::row_keys() const {
	if (!row_keys_) row_keys_ = std::make_shared<RowKeys>();
	return *row_keys_;
}

Dictionary BarSimNative::unit_row(const barsim::Unit& u) const {
	const RowKeys& k = row_keys();
	const auto vec3 = [](const RowKeys& keys, const barsim::Vec3& v) {
		Dictionary d;
		d[keys.x] = double(v.x);
		d[keys.y] = double(v.y);
		d[keys.z] = double(v.z);
		return d;
	};
	Dictionary row;
	row[k.unit_id] = u.id;
	row[k.unit_def_id] = u.def->id;
	row[k.team_id] = u.team;
	row[k.position] = vec3(k, u.pos);
	row[k.velocity] = vec3(k, u.speed);
	row[k.heading] = int(u.heading);
	row[k.heading_radians] = double(u.heading) * 3.14159265358979323846 / 32768.0;
	row[k.health] = double(u.health);
	row[k.max_health] = double(u.maxHealth);
	row[k.build_progress] = double(u.buildProgress);
	row[k.speed] = double(u.mover.currentSpeed);
	row[k.queue_size] = int64_t(u.queue.size());
	row[k.moving] = (u.mover.progress == barsim::MoveProgress::Active);
	row[k.ally_team_id] = u.allyTeam;
	row[k.activated] = u.activated;
	row[k.being_built] = u.beingBuilt;
	row[k.repeat] = sim_->GetUnitRepeat(u.id);
	row[k.waiting] = !u.queue.empty() && u.queue.front().id == barsim::CMD_WAIT;
	row[k.paralyze_damage] = double(u.paralyzeDamage);
	row[k.stunned] = u.stunned;
	row[k.is_dead] = u.isDead;         // killed; in the world until its script's Killed has finished
	row[k.self_d_countdown] = sim_->SelfDCountdown(u.id);   // slow updates left, 0 = not counting
	row[k.fire_state] = u.fireState;   // 0 hold fire, 1 return fire, 2 fire at will
	row[k.move_state] = u.moveState;   // 0 hold position, 1 manoeuvre, 2 roam
	row[k.experience] = double(u.cs.experience);
	row[k.neutral] = u.cs.neutral;
	if (u.isAir) {
		// an aircraft's axes (frontdir, rightdir, updir), how it stands with the
		// ground and whether it is coming down for good (CSolidObject::IsCrashing;
		// its health may be below zero while it does)
		row[k.front] = vec3(k, u.frontdir);
		row[k.right] = vec3(k, u.rightdir);
		row[k.up] = vec3(k, u.updir);
		row[k.is_air] = true;
		row[k.crashing] = u.crashing;
		row[k.landed] = u.air.aircraftState == barsim::AircraftState::Landed;
		row[k.autoland] = u.air.autoLand;
	}
#ifdef BARSIM_HAS_TRANSPORT
	if (u.tr.transporterId >= 0) {
		row[k.transporter_id] = u.tr.transporterId;
		row[k.in_void] = u.tr.inVoid;
	}
	if (!u.tr.transported.empty()) row[k.carrying] = int64_t(u.tr.transported.size());
#endif
	return row;
}

// The fields of a unit's row that differ from what it last showed. `own_side`:
// with the fields only its own side is told.
void BarSimNative::update_unit_row(UnitRow& kept, const barsim_godot::UnitView& v, bool own_side) const {
	using V = barsim_godot::UnitView;
	using barsim_godot::write_float, barsim_godot::write_int;
	Dictionary& row = kept.row;
	const RowKeys& k = row_keys();
	const auto write = [&](Dictionary& d, const barsim::Vec3& to) {
		write_float(d, k.x, to.x);
		write_float(d, k.y, to.y);
		write_float(d, k.z, to.z);
	};
	const auto write_axis = [&](const Variant& key, const barsim::Vec3& to) {
		Dictionary d = row[key];
		write(d, to);
	};
	const uint32_t f = v.fields;
	const double radians = double(v.heading) * 3.14159265358979323846 / 32768.0;
	if (kept.slots[0] != nullptr) {
		using barsim_godot::put_float, barsim_godot::put_int;
		using R = UnitRow;
		if (f & V::POSITION) {
			put_float(kept.slots[R::PX], v.pos.x);
			put_float(kept.slots[R::PY], v.pos.y);
			put_float(kept.slots[R::PZ], v.pos.z);
		}
		if (v.sight == 1) {
			if (f & V::VELOCITY) {
				put_float(kept.slots[R::VX], v.velocity.x);
				put_float(kept.slots[R::VY], v.velocity.y);
				put_float(kept.slots[R::VZ], v.velocity.z);
			}
			if (f & V::HEADING) {
				put_int(kept.slots[R::HEADING], v.heading);
				put_float(kept.slots[R::RADIANS], radians);
			}
			if (f & V::SPEED) put_float(kept.slots[R::SPEED], v.speed);
			if (f & V::HEALTH) put_float(kept.slots[R::HEALTH], v.health);
		}
		if ((f & ~uint32_t(V::POSITION | V::VELOCITY | V::HEADING | V::SPEED | V::HEALTH)) == 0) return;
	} else {
		if (f & V::POSITION) write(kept.position, v.pos);
		if (f & V::VELOCITY) write(kept.velocity, v.velocity);
		if (f & V::HEADING) {
			write_int(row, k.heading, v.heading);
			write_float(row, k.heading_radians, radians);
		}
		if (f & V::HEALTH) write_float(row, k.health, v.health);
		if (f & V::SPEED) write_float(row, k.speed, v.speed);
	}
	if (f & V::MAX_HEALTH) write_float(row, k.max_health, v.max_health);
	if (f & V::BUILD) write_float(row, k.build_progress, v.build);
	if (f & V::PARALYZE) write_float(row, k.paralyze_damage, v.paralyze);
	if (f & V::BITS) {
		row[k.being_built] = (v.bits & V::BEING_BUILT) != 0;
		row[k.stunned] = (v.bits & V::STUNNED) != 0;
		row[k.is_dead] = (v.bits & V::DEAD) != 0;
		row[k.neutral] = (v.bits & V::NEUTRAL) != 0;
	}
	if (f & V::ALLY) write_int(row, k.ally_team_id, v.ally_team);
	if (f & (V::BITS | V::ALLY)) row[k.enemy] = !v.allied && !(v.bits & V::NEUTRAL);
	if (f & V::AXES) {
		write_axis(k.front, v.front);
		write_axis(k.right, v.right);
		write_axis(k.up, v.up);
	}
	if (f & V::AIR) {
		row[k.crashing] = (v.bits & V::CRASHING) != 0;
		row[k.landed] = v.landed;
	}
	if (!own_side) return;
	if (f & V::AIR) row[k.autoland] = v.autoland;
	if (f & V::BITS) row[k.activated] = (v.bits & V::ACTIVATED) != 0;
	if (f & V::QUEUE) write_int(row, k.queue_size, v.queue);
	if (f & V::MORE) {
		row[k.moving] = (v.more & 1) != 0;
		row[k.repeat] = (v.more & 2) != 0;
		row[k.waiting] = (v.more & 4) != 0;
	}
	if (f & V::SELF_D) write_int(row, k.self_d_countdown, v.self_d);
	if (f & V::FIRE) write_int(row, k.fire_state, v.fire);
	if (f & V::MOVE) write_int(row, k.move_state, v.move);
	if (f & V::EXPERIENCE) write_float(row, k.experience, v.experience);
}

// A unit's row as it is told of for the first time (or where it is written anew).
Dictionary BarSimNative::new_unit_row(const barsim_godot::UnitView& v, bool los) const {
	using V = barsim_godot::UnitView;
	const RowKeys& k = row_keys();
	Dictionary row;
	if (v.sight == 1) {
		row = unit_row(*sim_->GetUnit(v.id));
		row[k.visibility] = k.los;
		row[k.flags] = k.flags_los;
		row[k.enemy] = !v.allied && !(v.bits & V::NEUTRAL);
		if (los && v.allied) {
			row[k.cloaked] = (v.bits & V::HIDDEN) != 0;
		} else if (los) {
			// what only its own side knows: its orders and its states
			static const char* const private_keys[] = {"queue_size", "moving", "repeat", "waiting", "self_d_countdown", "fire_state", "move_state", "experience", "activated", "autoland", "carrying"};
			for (const char* key : private_keys) row.erase(String(key));
		}
		return row;
	}
	row[k.unit_id] = v.id;
	row[k.visibility] = k.radar;
	row[k.flags] = k.flags_radar;
	row[k.team_id] = v.team;
	row[k.ally_team_id] = v.ally_team;
	row[k.enemy] = !(v.bits & V::NEUTRAL);
	row[k.position] = vec3_dict(v.pos);
	row["typed"] = v.sight == 3;
	if (v.sight == 3) row[k.unit_def_id] = v.def;
	return row;
}

bool BarSimNative::load_feature_defs_json(const String& text) {
	if (!defs_loaded_ || sim_) {
		error_ = "load_feature_defs_json goes after load_defs_json and before init";
		return false;
	}
	const CharString utf8 = text.utf8();
	if (!defs_.LoadFeatureDefsJsonText(std::string_view(utf8.get_data(), size_t(utf8.length())), error_)) return false;
	error_.clear();
	return true;
}

int64_t BarSimNative::create_feature(const String& def_name, double x, double z, int64_t heading, int64_t requested_id, int64_t team) {
	if (!sim_) { error_ = "not initialised"; return -1; }
	const CharString utf8 = def_name.utf8();
	const int def_index = sim_->Defs().FindFeatureDef(std::string_view(utf8.get_data(), size_t(utf8.length())));
	if (def_index < 0) { error_ = "unknown feature definition"; return -1; }
	return sim_->CreateFeature(def_index, float(x), float(z), int16_t(heading), &error_, int(requested_id), int(team));
}

int64_t BarSimNative::create_feature_above(const String& def_name, double x, double z, double height_above_ground, int64_t heading, int64_t requested_id, int64_t team) {
	if (!sim_) { error_ = "not initialised"; return -1; }
	const CharString utf8 = def_name.utf8();
	const int def_index = sim_->Defs().FindFeatureDef(std::string_view(utf8.get_data(), size_t(utf8.length())));
	if (def_index < 0) { error_ = "unknown feature definition"; return -1; }
	return sim_->CreateFeatureAbove(def_index, float(x), float(z), float(height_above_ground), int16_t(heading), &error_, int(requested_id), int(team));
}

void BarSimNative::finalize_pathing() {
	if (sim_) sim_->FinalizePathing();
}

int64_t BarSimNative::queued_path_updates() const { return sim_ ? int64_t(sim_->QueuedPathUpdates()) : 0; }

int64_t BarSimNative::feature_def_geothermal(const String& def_name) const {
	const CharString utf8 = def_name.utf8();
	const int def_index = defs_.FindFeatureDef(std::string_view(utf8.get_data(), size_t(utf8.length())));
	return def_index < 0 ? -1 : int64_t(defs_.featureDefs[size_t(def_index)].geoThermal ? 1 : 0);
}

int64_t BarSimNative::feature_blocking_state(int64_t feature_id) const {
	const barsim::Feature* f = sim_ ? sim_->GetFeature(int(feature_id)) : nullptr;
	return f == nullptr ? -1 : int64_t(int(f->blocking) | (int(f->collidable) << 1));
}

bool BarSimNative::destroy_feature(int64_t feature_id) {
	return sim_ && sim_->DestroyFeature(int(feature_id));
}

bool BarSimNative::set_feature_blocking(int64_t feature_id, bool blocking, bool collidable) {
	return sim_ && sim_->SetFeatureBlocking(int(feature_id), blocking, collidable);
}

int64_t BarSimNative::feature_count() const { return sim_ ? int64_t(sim_->FeatureCount()) : 0; }

int64_t BarSimNative::feature_revision() const { return sim_ ? int64_t(sim_->FeatureRevision()) : 0; }

namespace {

// (made once, as the units' keys are)
struct FeatureKeys {
#define K(name) Variant name = String(#name)
	K(blocking); K(dying); K(energy); K(feature_def_id); K(feature_def_name); K(feature_id); K(flags_bits); K(footprint_x); K(footprint_z); K(front);
	K(geothermal); K(heading_radians); K(health); K(height); K(in_los); K(max_health); K(metal); K(model); K(position); K(radius); K(reclaim_left);
	K(reclaimable); K(remove_frame); K(right); K(team_id); K(up); K(visibility); K(visible); K(visual_ref);
	K(x); K(y); K(z); K(los);
#undef K
};

const FeatureKeys& feature_keys() {
	static const FeatureKeys* k = new FeatureKeys;   // (Variants must not outlive the engine's types: never freed)
	return *k;
}

}  // namespace

Dictionary BarSimNative::feature_row(const barsim::Feature& f) const {
	const FeatureKeys& k = feature_keys();
	const auto place = [&](const barsim::Vec3& v) {
		Dictionary d;
		d[k.x] = double(v.x);
		d[k.y] = double(v.y);
		d[k.z] = double(v.z);
		return d;
	};
	Dictionary row;
	row[k.feature_id] = f.id;
	row[k.feature_def_id] = f.def->id;
	row[k.feature_def_name] = String::utf8(f.def->name.c_str());
	row[k.model] = String::utf8(f.def->model.c_str());
	row[k.team_id] = f.team;
	row[k.position] = place(f.pos);
	row[k.heading_radians] = double(f.heading) * 3.14159265358979323846 / 32768.0;
	// CSolidObject's axes: a gravestone leans, a wreck in a crater tilts
	// with the ground; the heading alone is only the turn about the up axis
	row[k.front] = place(f.cs.frontdir);
	row[k.right] = place(f.cs.rightdir);
	row[k.up] = place(f.cs.updir);
	row[k.radius] = double(f.radius);
	row[k.height] = double(f.height);
	row[k.footprint_x] = f.xsize;
	row[k.footprint_z] = f.zsize;
	row[k.health] = double(f.health);
	row[k.max_health] = double(f.def->health);
	row[k.blocking] = f.blocking;
	row[k.reclaimable] = f.def->reclaimable;
	row[k.reclaim_left] = double(f.reclaimLeft);
	row[k.metal] = double(f.resources.metal);
	row[k.energy] = double(f.resources.energy);
	row[k.geothermal] = f.def->geoThermal;
	row[k.dying] = f.Dying();
	row[k.remove_frame] = f.removeFrame;
	row[k.flags_bits] = (f.def->reclaimable ? 1 : 0) | (f.blocking ? 2 : 0) | (f.def->geoThermal ? 4 : 0);
	row[k.visual_ref] = row[k.model];
	row[k.in_los] = true;                  // (BAR's featureVisibility is 3: all features are shown)
	row[k.visible] = true;
	row[k.visibility] = k.los;
	return row;
}

Array BarSimNative::features() const {
	Array rows;
	if (!sim_) return rows;
	for (int id : sim_->FeatureIds()) rows.push_back(feature_row(*sim_->GetFeature(id)));
	return rows;
}

Dictionary BarSimNative::feature_changes(bool all) {
	Dictionary result;
	if (!sim_) return result;
	ahead_.Settle();
	if (all || !features_fresh_ || prepared_touches_ != ahead_.Touches() || features_.frame != sim_.quiet()->Frame())
		barsim_godot::MakeFeatures(*sim_.quiet(), all, features_told_, features_);
	features_fresh_ = false;
	features_revision_ = sim_.quiet()->FeatureRevision();
	Array rows;
	PackedInt32Array still;
	for (const barsim_godot::FeatureChange& change : features_.changed) {
		if (size_t(change.id) >= features_told_.size()) features_told_.resize(size_t(change.id) + 256);
		features_told_[size_t(change.id)] = change.now;
		if (!change.placed) still.push_back(change.id);
		rows.push_back(feature_row(*sim_.quiet()->GetFeature(change.id)));
	}
	for (const int id : features_.removed) features_told_[size_t(id)] = barsim_godot::FeatureSeen();
	result["rows"] = rows;
	result["removed"] = ints(features_.removed);
	result["still"] = still;
	result["count"] = int64_t(features_.count);
	return result;
}

Array BarSimNative::units() const {
	Array rows;
	if (!sim_) return rows;
	for (int id : sim_->UnitIds()) rows.push_back(unit_row(*sim_->GetUnit(id)));
	return rows;
}

Dictionary BarSimNative::unit(int64_t unit_id) const {
	if (!sim_) return Dictionary();
	const barsim::Unit* u = sim_->GetUnit(int(unit_id));
	return u ? unit_row(*u) : Dictionary();
}

bool BarSimNative::set_ally_team(int64_t team, int64_t ally_team) {
	return sim_ && sim_->SetAllyTeam(int(team), int(ally_team));
}

bool BarSimNative::set_metal_map(const PackedFloat32Array& amounts) {
	if (!sim_) return false;
	std::vector<float> values(size_t(amounts.size()));
	if (!values.empty()) std::memcpy(values.data(), amounts.ptr(), values.size() * sizeof(float));
	return sim_->SetMetalMap(std::move(values));
}

void BarSimNative::set_max_metal(double max_metal) {
	if (sim_) sim_->SetMaxMetal(float(max_metal));
}

void BarSimNative::set_extractor_radius(double radius) {
	if (sim_) sim_->SetExtractorRadius(float(radius));
}

void BarSimNative::set_tidal(double strength) {
	if (sim_) sim_->SetTidal(float(strength));
}

void BarSimNative::set_wind(double min_strength, double max_strength) {
	if (sim_) sim_->SetWind(float(min_strength), float(max_strength));
}

bool BarSimNative::set_team_resource(int64_t team, const String& what, double value) {
	if (!sim_) return false;
	const CharString utf8 = what.utf8();
	return sim_->SetTeamResource(int(team), std::string_view(utf8.get_data(), size_t(utf8.length())), float(value));
}

PackedInt32Array BarSimNative::team_ids() const {
	PackedInt32Array ids;
	if (!sim_) return ids;
	for (int team : sim_->TeamIds()) ids.push_back(team);
	return ids;
}

Dictionary BarSimNative::team_stats(int64_t team) const {
	Dictionary d;
	const barsim::Team* t = sim_ ? sim_->GetTeam(int(team)) : nullptr;
	if (t == nullptr || !t->active) return d;
	using S = barsim::TeamStatistics;
	const auto column = [&](const char* name, auto value) {
		PackedFloat32Array values;
		values.resize(int64_t(t->statHistory.size()));
		float* out = values.ptrw();
		for (const S& s : t->statHistory) *out++ = float(value(s));
		d[String(name)] = values;
	};
	column("frame", [](const S& s) { return s.frame; });
	column("metal_produced", [](const S& s) { return s.metalProduced; });
	column("metal_used", [](const S& s) { return s.metalUsed; });
	column("metal_excess", [](const S& s) { return s.metalExcess; });
	column("energy_produced", [](const S& s) { return s.energyProduced; });
	column("energy_used", [](const S& s) { return s.energyUsed; });
	column("energy_excess", [](const S& s) { return s.energyExcess; });
	column("damage_dealt", [](const S& s) { return s.damageDealt; });
	column("damage_received", [](const S& s) { return s.damageReceived; });
	column("units_produced", [](const S& s) { return s.unitsProduced; });
	column("units_killed", [](const S& s) { return s.unitsKilled; });
	column("units_died", [](const S& s) { return s.unitsDied; });
	return d;
}

Dictionary BarSimNative::team_resources(int64_t team) const {
	Dictionary d;
	const barsim::Team* t = sim_ ? sim_->GetTeam(int(team)) : nullptr;
	if (t == nullptr || !t->active) return d;
	d["team_id"] = team;
	d["ally_team_id"] = sim_->AllyTeamOf(int(team));
	static const char* const names[2] = {"metal", "energy"};
	for (size_t i = 0; i < 2; ++i) {
		const String name(names[i]);
		d[name] = double(t->res[i]);
		d[name + String("_storage")] = double(t->resStorage[i]);
		d[name + String("_pull")] = double(t->resPrevPull[i]);
		d[name + String("_income")] = double(t->resPrevIncome[i]);
		d[name + String("_expense")] = double(t->resPrevExpense[i]);
		d[name + String("_share")] = double(t->resShare[i]);
		d[name + String("_sent")] = double(t->resPrevSent[i]);
		d[name + String("_received")] = double(t->resPrevReceived[i]);
		d[name + String("_excess")] = double(t->resPrevExcess[i]);
	}
	return d;
}

Dictionary BarSimNative::unit_economy(int64_t unit_id) const {
	Dictionary d;
	const barsim::Unit* u = sim_ ? sim_->GetUnit(int(unit_id)) : nullptr;
	if (u == nullptr) return d;
	d["unit_id"] = u->id;
	d["activated"] = u->activated;
	d["being_built"] = u->beingBuilt;
	d["onoffable"] = u->def->onoffable;
	d["metal_make"] = double(u->eco.resourcesMake.metal);
	d["metal_use"] = double(u->eco.resourcesUse.metal);
	d["energy_make"] = double(u->eco.resourcesMake.energy);
	d["energy_use"] = double(u->eco.resourcesUse.energy);
	d["metal_extract"] = double(u->eco.metalExtract);
	d["metal_storage"] = double(u->eco.storage.metal);
	d["energy_storage"] = double(u->eco.storage.energy);
	return d;
}

int64_t BarSimNative::unit_is_building(int64_t unit_id) const {
	return sim_ ? sim_->GetUnitIsBuilding(int(unit_id)) : -1;
}

PackedInt32Array BarSimNative::unit_queue(int64_t unit_id, int64_t limit) const {
	PackedInt32Array ids;
	const barsim::Unit* u = sim_ ? sim_->GetUnit(int(unit_id)) : nullptr;
	if (u == nullptr) return ids;
	for (size_t i = 0; i < u->queue.size() && int64_t(i) < limit; ++i) ids.push_back(u->queue[i].id);
	return ids;
}

Array BarSimNative::unit_orders(int64_t unit_id, int64_t limit) const {
	Array rows;
	const barsim::Unit* u = sim_ ? sim_->GetUnit(int(unit_id)) : nullptr;
	if (u == nullptr) return rows;
	for (size_t i = 0; i < u->queue.size() && int64_t(i) < limit; ++i) {
		const barsim::Command& c = u->queue[i];
		Dictionary row;
		PackedFloat32Array params;
		for (int p = 0; p < c.numParams; ++p) params.push_back(c.params[p]);
		row["command_id"] = c.id;
		row["options"] = int(c.options);
		row["params"] = params;
		row["tag"] = int64_t(c.tag);
		rows.push_back(row);
	}
	return rows;
}

PackedInt32Array BarSimNative::unit_queue_tags(int64_t unit_id, int64_t limit) const {
	PackedInt32Array tags;
	const barsim::Unit* u = sim_ ? sim_->GetUnit(int(unit_id)) : nullptr;
	if (u == nullptr) return tags;
	for (size_t i = 0; i < u->queue.size() && int64_t(i) < limit; ++i) tags.push_back(int32_t(u->queue[i].tag));
	return tags;
}

double BarSimNative::wind_strength() const { return sim_ ? double(sim_->Env().curWindStrength) : 0.0; }

Dictionary BarSimNative::unit_piece_pose(int64_t unit_id, int64_t known_hash) const {
	Dictionary d;
	if (!sim_) return d;
	const barsim::Unit* u = sim_->GetUnit(int(unit_id));
	const barsim::CUnitScript* script = sim_.quiet()->UnitScript(int(unit_id));
	if (u == nullptr || script == nullptr || script->localModel.def == nullptr || script->localModel.pieces.empty()) return d;
	// a copy: bringing the cached transforms up to date must not write to the sim
	barsim::LocalModel model = script->localModel;
	const int count = int(model.pieces.size());
	PackedFloat32Array matrices;
	PackedByteArray visible;
	matrices.resize(int64_t(count) * 16);
	visible.resize(count);
	float* out = matrices.ptrw();
	uint8_t* shown = visible.ptrw();
	uint64_t hash = 1469598103934665603ull;      // FNV-1a over the bytes handed out
	for (int i = 0; i < count; ++i) {
		std::memcpy(out + size_t(i) * 16, model.GetModelSpaceMatrix(i), 16 * sizeof(float));
		shown[i] = model.pieces[size_t(i)].scriptSetVisible ? 1 : 0;
	}
	const auto mix = [&hash](const uint8_t* bytes, size_t size) {
		for (size_t i = 0; i < size; ++i) { hash ^= bytes[i]; hash *= 1099511628211ull; }
	};
	mix(reinterpret_cast<const uint8_t*>(out), size_t(count) * 16 * sizeof(float));
	mix(shown, size_t(count));
	const int64_t digest = int64_t(hash & 0x7fffffffffffffffull);
	d["unit_id"] = u->id;
	d["generation"] = (u->id >= 0 && size_t(u->id) < unit_generations_.size()) ? int64_t(unit_generations_[size_t(u->id)]) : int64_t(0);
	d["frame"] = sim_->Frame();
	d["model"] = String::utf8(model.def->name.c_str());
	d["piece_count"] = count;
	d["hash"] = digest;
	if (digest != known_hash) {
		d["matrices"] = matrices;
		d["visible"] = visible;
	}
	return d;
}

int64_t BarSimNative::unit_def_id(const String& name) const {
	const CharString utf8 = name.utf8();
	const barsim::UnitDef* ud = defs_.FindByName(std::string_view(utf8.get_data(), size_t(utf8.length())));
	return ud ? ud->id : -1;
}

Dictionary BarSimNative::unit_def(int64_t unit_def_id) const {
	Dictionary d;
	const barsim::UnitDef* ud = defs_.Find(int(unit_def_id));
	if (ud == nullptr) return d;
	d["id"] = ud->id;
	d["name"] = String::utf8(ud->name.c_str());
	d["health"] = double(ud->health);
	d["speed"] = double(ud->speed);
	d["turn_rate"] = double(ud->turnRate);
	d["xsize"] = ud->xsize;
	d["zsize"] = ud->zsize;
	d["mobile"] = ud->moveDef >= 0 || ud->IsAirUnit();   // has a mover that takes it places (Unit::IsMobile)
	d["can_move"] = ud->canMove;
	d["metal_cost"] = double(ud->metalCost);
	d["energy_cost"] = double(ud->energyCost);
	d["onoffable"] = ud->onoffable;
	d["is_factory"] = ud->isFactory;
	d["is_builder"] = ud->isBuilder;
	d["is_extractor"] = ud->isExtractor;
	d["metal_storage"] = double(ud->storage.metal);
	d["energy_storage"] = double(ud->storage.energy);
	d["extracts_metal"] = double(ud->extractsMetal);
	d["build_speed"] = double(ud->buildSpeed);
	d["build_distance"] = double(ud->buildDistance);
	d["can_assist"] = ud->canAssist;
	d["can_repair"] = ud->canRepair;
	d["can_reclaim"] = ud->canReclaim;
	d["can_guard"] = ud->canGuard;
	d["can_restore"] = ud->canRestore;
	d["can_cloak"] = sim_ && sim_->SensorDefOf(*ud).canCloak;
	// UnitDef::CanAttack and CanChangeFireState (CCommandAI's descriptors)
	d["can_attack"] = ud->canAttack && (ud->canKamikaze || ud->numWeapons > 0 || ud->isFactory);
	d["can_change_fire_state"] = ud->canFireControl && (ud->canKamikaze || ud->numWeapons > 0 || ud->isFactory);
	// aircraft have no move class: "mobile" alone does not say they move
	d["is_air"] = ud->IsAirUnit();
	d["is_strafing_air"] = ud->IsStrafingAirUnit();
	d["area_attack"] = ud->IsStrafingAirUnit() && ud->canAttack && ud->numWeapons > 0;   // CAirCAI's CMD_AREA_ATTACK
#ifdef BARSIM_HAS_TRANSPORT
	d["is_transport"] = ud->IsTransportUnit();
	d["transport_capacity"] = ud->air.transportCapacity;
	d["can_resurrect"] = ud->canResurrect;
	d["can_capture"] = ud->canCapture;
	d["movers_guard"] = true;                  // GUARD is every mover's (CMobileCAI::ExecuteGuard)
#else
	d["is_transport"] = false;
	d["can_resurrect"] = false;
	d["can_capture"] = false;
	d["movers_guard"] = ud->IsStrafingAirUnit();
#endif
	d["footprint_radius"] = double(std::max(ud->xsize, ud->zsize)) * 4.0;
	d["sight_distance"] = double(ud->sightDistance);
	if (sim_ && sim_->LosEnabled()) {
		const auto& sensors = sim_->Los().sensorDefs;
		const auto found = sensors.find(ud->id);
		if (found != sensors.end()) {
			d["radar_radius"] = found->second.radarRadius;
			d["jammer_radius"] = found->second.jammerRadius;
			d["sonar_radius"] = found->second.sonarRadius;
		}
	}
	// its weapons as the definitions have them, for range rings and statistics
	if (const barsim::CombatUnitDef* combat = defs_.CombatOf(*ud)) {
		Array weapons;
		for (const barsim::UnitDefWeapon& mount : combat->weapons) {
			if (mount.def < 0 || size_t(mount.def) >= defs_.combat.weaponDefs.size()) continue;
			const barsim::WeaponDef& wd = defs_.combat.weaponDefs[size_t(mount.def)];
			Dictionary w;
			w["weapon_def_id"] = wd.id;
			w["type"] = String::utf8(wd.typeName.c_str());
			w["range"] = double(wd.range);
			w["reload"] = double(wd.reload);
			w["salvo"] = wd.salvoSize * wd.projectilesPerShot;
			w["damage"] = wd.damages.empty() ? 0.0 : double(wd.damages[0]);
			w["area_of_effect"] = double(wd.damageAreaOfEffect);
			w["paralyzer"] = wd.paralyzer;
			w["stockpile"] = wd.stockpile;
			w["manual_fire"] = wd.manualFire;
			w["interceptor"] = wd.interceptor;
			w["projectile_speed"] = double(wd.projectileSpeed);   // elmos a frame (0: hits at once)
			w["slaved"] = mount.slavedTo > 0;
			Array only;
			for (const std::string& name : mount.onlyTargetNames) only.push_back(String::utf8(name.c_str()));
			w["only_targets"] = only;
			weapons.push_back(w);
		}
		d["weapons"] = weapons;
	}
	d["can_fight"] = ud->canFight;
	d["can_patrol"] = ud->canPatrol;
	d["can_repeat"] = ud->canRepeat;
	d["num_weapons"] = ud->numWeapons;
	PackedInt32Array build_options;
	for (int id : ud->buildOptions) build_options.push_back(id);
	d["build_options"] = build_options;
	d["move_def"] = ud->moveDef >= 0 ? String::utf8(defs_.moveDefs[size_t(ud->moveDef)].name.c_str()) : String();
	if (const barsim::CombatUnitDef* cd = defs_.CombatOf(*ud)) {
		d["has_combat_def"] = true;
		d["self_d_countdown"] = cd->selfDCountdown;
		d["self_d_explosion"] = String::utf8(cd->selfDExplosion.c_str());
		d["death_explosion"] = String::utf8(cd->deathExplosion.c_str());
		d["corpse"] = String::utf8(cd->corpse.c_str());
		d["weapon_count"] = int64_t(cd->weapons.size());
		d["max_weapon_range"] = double(cd->maxWeaponRange);
		d["can_manual_fire"] = cd->canManualFire;
	} else {
		d["has_combat_def"] = false;
	}
	return d;
}

PackedVector3Array BarSimNative::ground_ring(const Vector3& center, double radius, int64_t segments, double lift) const {
	PackedVector3Array points;
	if (segments <= 0) return points;
	points.resize(segments * 2);
	Vector3* out = points.ptrw();
	// (GDScript: angle := TAU * step / segments, all in doubles; the place in
	// doubles; Vector3 keeps floats)
	constexpr double tau = 6.2831853071795864769252867666;
	Vector3 last;
	for (int64_t step = 0; step <= segments; ++step) {
		const double angle = tau * double(step) / double(segments);
		const double x = double(center.x) + std::cos(angle) * radius, z = double(center.z) + std::sin(angle) * radius;
		const Vector3 at(float(x), float(ground_height(x, z) + lift), float(z));
		if (step > 0) {
			*out++ = last;
			*out++ = at;
		}
		last = at;
	}
	return points;
}

int64_t BarSimNative::unit_def_count() const { return int64_t(defs_.unitDefs.size()); }

double BarSimNative::ground_height(double x, double z) const {
	if (!sim_.held()) return 0.0;
	const barsim::Map& map = sim_.unsettled()->GetMap();
	if (!ahead_.Busy()) return double(map.HeightReal(float(x), float(z)));
	// Map::HeightReal on the heights before the step under way
	const float fx = std::clamp(float(x), 0.0f, map.MaxX()) / float(barsim::SQUARE_SIZE), fz = std::clamp(float(z), 0.0f, map.MaxZ()) / float(barsim::SQUARE_SIZE);
	const size_t stride = size_t(map.mapx) + 1, at = size_t(fx) + size_t(fz) * stride;
	const float dx = fx - float(int(fx)), dz = fz - float(int(fz));
	const float h10 = ground_view_[at + 1], h01 = ground_view_[at + stride];
	if (dx + dz < 1.0f) {
		const float h00 = ground_view_[at];
		return double(h00 + dx * (h10 - h00) + dz * (h01 - h00));
	}
	const float h11 = ground_view_[at + 1 + stride];
	return double(h11 + (1.0f - dx) * (h01 - h11) + (1.0f - dz) * (h10 - h11));
}

Dictionary BarSimNative::map_info() const {
	Dictionary d;
	if (!sim_) return d;
	const barsim::Map& map = sim_->GetMap();
	d["mapx"] = map.mapx;
	d["mapy"] = map.mapy;
	d["size_x"] = map.mapx * barsim::SQUARE_SIZE;
	d["size_z"] = map.mapy * barsim::SQUARE_SIZE;
	d["gravity"] = double(map.gravity);
	// the metal map's step (Sim::SetMaxMetal), -1 when none was set
	d["max_metal"] = sim_->GetMetalMap().HasMetalScale() ? double(sim_->GetMetalMap().MetalScale()) : -1.0;
	return d;
}

namespace {

std::string to_std(const String& text) {
	const CharString utf8 = text.utf8();
	return std::string(utf8.get_data(), size_t(utf8.length()));
}

}  // namespace

bool BarSimNative::load_combat_defs_json(const String& text) {
	if (!defs_loaded_ || sim_) {
		error_ = "load_combat_defs_json goes after load_defs_json and before init";
		return false;
	}
	const CharString utf8 = text.utf8();
	if (!defs_.LoadCombatDefsJsonText(std::string_view(utf8.get_data(), size_t(utf8.length())), error_)) return false;
	barsim::GiveCommandUnits(defs_);
	error_.clear();
	return true;
}

void BarSimNative::set_map_hardness(double map_hardness, const PackedFloat32Array& terrain_type_hardness) {
	if (!sim_) return;
	std::vector<float> hardness(size_t(terrain_type_hardness.size()));
	for (size_t i = 0; i < hardness.size(); ++i) hardness[i] = terrain_type_hardness[int64_t(i)];
	sim_->SetMapHardness(float(map_hardness), hardness);
}

// Shared paths for groups (Sim::SetGroupPaths): before the first step of a match.
bool BarSimNative::set_group_paths(bool on) {
	return sim_ != nullptr && sim_->SetGroupPaths(on);
}

// Whether players may take units under direct control (a match option, on by
// default); and who drives a unit: -2 nobody, -1 the local player of a match
// without a network, else the player's number.
bool BarSimNative::set_direct_control_allowed(bool on) {
	if (!sim_) return false;
	sim_->SetDirectControlAllowed(on);
	return true;
}

int64_t BarSimNative::unit_direct_controller(int64_t unit_id) const {
	return sim_ ? sim_->DirectController(int(unit_id)) : -2;
}

bool BarSimNative::set_synced_random_seed(int64_t seed) {
	if (!sim_ || seed < 0) return false;
	seed_ = uint64_t(seed);
	seed_set_ = true;
	sim_->SetSyncedRandomSeed(seed_);
	return true;
}

int64_t BarSimNative::synced_random_position() const { return sim_ ? int64_t(sim_->SyncedRandomPosition()) : -1; }

void BarSimNative::set_wind_vector(double x, double z) {
	if (sim_) sim_->SetWindVector(float(x), float(z));
}

bool BarSimNative::set_unit_paralyze_damage(int64_t unit_id, double value) {
	return sim_ && sim_->SetUnitParalyzeDamage(int(unit_id), float(value));
}

bool BarSimNative::start_unit_spawned(int64_t unit_id, double paralyze_damage) {
	if (!sim_ || sim_->GetUnit(int(unit_id)) == nullptr) return false;
	spawn_drop_.Spawned(*sim_, int(unit_id), float(paralyze_damage));
	return true;
}

Dictionary BarSimNative::lua_start(const Dictionary& config) {
	Dictionary result;
	result["ok"] = false;
	if (!sim_ || lua_host_ != nullptr || sim_->UnitCount() > 0 || sim_->FeatureCount() > 0) {
		error_ = "lua_start goes after init and before any feature or unit, once";
		result["error"] = String::utf8(error_.c_str());
		return result;
	}
	barsim::lua::HostConfig host_config;
	host_config.vfsDir = to_std(String(config.get("vfs_dir", "")));
	host_config.luaDefsDir = to_std(String(config.get("lua_defs_dir", "")));
	const PackedStringArray gadgets = config.get("gadgets", PackedStringArray());
	for (int64_t i = 0; i < gadgets.size(); ++i) host_config.gadgets.push_back(to_std(gadgets[i]));
	host_config.allGadgets = bool(config.get("all_gadgets", false));
	host_config.echo = bool(config.get("echo", false));
	const Dictionary mod_options = config.get("mod_options", Dictionary());
	const Array option_keys = mod_options.keys();
	for (int64_t i = 0; i < option_keys.size(); ++i) host_config.modOptions[to_std(String(option_keys[i]))] = to_std(String(mod_options[option_keys[i]]));
	const Array teams = config.get("teams", Array());
	for (int64_t i = 0; i < teams.size(); ++i) {
		const Dictionary spec = teams[i];
		barsim::lua::TeamSetup team;
		team.team = int(int64_t(spec.get("team", 0)));
		team.allyTeam = int(int64_t(spec.get("ally_team", team.team)));
		team.side = to_std(String(spec.get("side", "")));
		team.leader = int(int64_t(spec.get("leader", -1)));
		team.isAI = bool(spec.get("is_ai", false));
		team.luaAI = to_std(String(spec.get("lua_ai", "")));
		team.aiName = to_std(String(spec.get("ai_name", "")));
		host_config.teams.push_back(team);
	}
	// how the commanders are placed (start_position) and the start script's boxes
	host_config.startPosType = int(int64_t(config.get("start_pos_type", 0)));
	const Dictionary boxes = config.get("start_boxes", Dictionary());
	const Array box_keys = boxes.keys();
	for (int64_t i = 0; i < box_keys.size(); ++i) {
		const Array box = boxes[box_keys[i]];
		if (box.size() != 4) continue;
		std::array<float, 4>& b = host_config.startBoxes[int(int64_t(box_keys[i]))];
		for (int k = 0; k < 4; ++k) b[size_t(k)] = float(double(box[k]));
	}
	// the boxes that are polygons ({ally team: [x0, z0, x1, z1, ...]} in elmos): a start
	// outside one is refused before the gadgets are asked (inside_start_polygon)
	start_polygons_.clear();
	const Dictionary polygons = config.get("start_polygons", Dictionary());
	const Array polygon_keys = polygons.keys();
	for (int64_t i = 0; i < polygon_keys.size(); ++i) {
		const PackedFloat64Array flat = polygons[polygon_keys[i]];
		if (flat.size() < 6 || flat.size() % 2 != 0) continue;
		std::vector<double>& ring = start_polygons_[int(int64_t(polygon_keys[i]))];
		for (int64_t k = 0; k < flat.size(); ++k) ring.push_back(flat[k]);
	}
	host_config.gaiaTeam = int(int64_t(config.get("gaia_team", -1)));
	host_config.playerTeam = int(int64_t(config.get("player_team", 0)));
	host_config.spectator = bool(config.get("spectator", false));
	// the humans of a match over the network, in player order
	const Array players = config.get("players", Array());
	for (int64_t i = 0; i < players.size(); ++i) {
		const Dictionary spec = players[i];
		barsim::lua::PlayerSetup player;
		player.id = int(i);
		player.team = int(int64_t(spec.get("team", 0)));
		player.name = to_std(String(spec.get("name", "Player")));
		host_config.players.push_back(player);
	}
	auto host = std::make_unique<barsim::lua::LuaHost>();
	// NETMSG_RANDSEED: what BAR's Lua draws or seeds while it loads leaves no
	// trace; the stream is put back where it was once the hosts have loaded
	// (here and after lua_run_gaia), as the runner does
	lua_stream_seed_ = sim_->SyncedRandomSeed();
	lua_stream_pos_ = sim_->SyncedRandomPosition();
	// the stand-ins' own construction call-ins are asked before the gadgets'
	barsim::Sim::ConstructionCallins callins;
	gadgets_.Install(*sim_, callins);
	if (!host->Init(*sim_, host_config, error_, callins)) {
		// the host may have set itself as the sim's listener before it failed
		sim_->SetListener(nullptr);
		host.reset();
		apply_gadgets();
		result["error"] = String::utf8(error_.c_str());
		return result;
	}
	// the unsynced half of LuaRules for a Lua AI that thinks there (STAI), on the one
	// machine that runs it: its messages are taken, not heard (take_local_ai_messages)
	ai_controller_ = false;
	ai_catch_up_ = false;
	ai_deliver_ = true;
	ai_messages_.clear();
	if (bool(config.get("local_ai_controller", false))) {
		barsim::lua::UnsyncedConfig ai;
		ai.seed = uint64_t(int64_t(config.get("local_ai_seed", 1)));
		ai.deliver = false;
		ai.playerId = 0;
		// the unsynced gadgets the AI needs (STAI: BAR's AI loader), not all of draw.lua's,
		// whose drawing ones ask for what nothing draws here
		const PackedStringArray ai_gadgets = config.get("local_ai_gadgets", PackedStringArray());
		for (int64_t i = 0; i < ai_gadgets.size(); ++i) ai.gadgets.push_back(to_std(ai_gadgets[i]));
		if (!host->StartUnsynced(ai, error_)) {
			sim_->SetListener(nullptr);
			host.reset();
			apply_gadgets();
			result["error"] = String::utf8(error_.c_str());
			return result;
		}
		ai_controller_ = true;
		ai_catch_up_ = bool(config.get("local_ai_catch_up", false));
		// a network match: what the AI says goes to everybody as its host's lockstep
		// order (BarLockstepGame::Step takes it), heard on every machine on one frame
		ai_deliver_ = bool(config.get("local_ai_deliver", true));
	}
	lua_host_ = std::move(host);
	sim_->SetSyncedRandomSeed(lua_stream_seed_, lua_stream_pos_);
	lua_game_started_ = false;
	lua_preloaded_ = false;
	lua_vfs_dir_ = host_config.vfsDir;
	lua_teams_ = host_config.teams;
	lua_defs_dir_ = host_config.luaDefsDir;
	PackedStringArray loaded;
	for (const barsim::lua::GadgetStatus& status : lua_host_->Gadgets()) {
		if (status.loaded) loaded.push_back(String::utf8(status.file.c_str()));
	}
	PackedStringArray failures;
	for (const auto& failure : lua_host_->LoadFailures()) failures.push_back(String::utf8((failure.first + ": " + failure.second).c_str()));
	result["ok"] = true;
	result["gadgets"] = loaded;
	result["load_failures"] = failures;
	error_.clear();
	return result;
}

int64_t BarSimNative::lua_run_gaia() {
	if (!sim_ || lua_host_ == nullptr) { error_ = "lua_run_gaia needs lua_start first"; return -1; }
	barsim::lua::HostConfig config;
	config.vfsDir = lua_vfs_dir_;
	config.luaDefsDir = lua_defs_dir_;
	config.handle = "LuaGaia";
	config.secondary = true;             // feature ids come from the sim's own pool
	barsim::lua::LuaHost gaia;
	const bool started = gaia.Init(*sim_, config, error_);
	// this host puts the definitions export's own two teams in place, each in an
	// ally team of its own: the match's are put back
	for (const barsim::lua::TeamSetup& team : lua_teams_) sim_->SetAllyTeam(team.team, team.allyTeam);
	if (!started) return -1;
	sim_->SetSyncedRandomSeed(lua_stream_seed_, lua_stream_pos_);
	error_.clear();
	for (const std::string& e : gaia.Errors()) error_ += (error_.empty() ? "" : "\n") + e;
	return int64_t(sim_->FeatureCount());
}

bool BarSimNative::lua_active() const { return lua_host_ != nullptr; }

PackedStringArray BarSimNative::lua_errors() const {
	PackedStringArray errors;
	if (lua_host_ != nullptr) {
		for (const std::string& e : lua_host_->Errors()) errors.push_back(String::utf8(e.c_str()));
	}
	return errors;
}

String BarSimNative::lua_api_gaps() const {
	return lua_host_ != nullptr ? String::utf8(lua_host_->ApiGapReport().c_str()) : String();
}

PackedFloat32Array BarSimNative::take_tree_burns() {
	PackedFloat32Array out;
	for (float v : tree_burns_) out.push_back(v);
	tree_burns_.clear();
	return out;
}

PackedFloat32Array BarSimNative::take_script_fx() {
	PackedFloat32Array out;
	if (ahead_.Busy()) return out;     // (asked every drawn frame: what that step brings comes when it is taken)
	if (!sim_) return out;
	// (the default profile's, from the script; the exact profile's come through Lua)
	for (const barsim::Sim::ScriptFx& ev : sim_.quiet()->TakeScriptFx()) {
		out.push_back(float(ev.unit));
		out.push_back(float(ev.index));
		out.push_back(float(ev.param));
		out.push_back(ev.distortion ? 1.0f : 0.0f);
	}
	if (lua_host_ == nullptr) return out;
	for (const barsim::lua::ScriptFxEvent& ev : lua_host_.quiet()->TakeScriptFxEvents()) {
		out.push_back(float(ev.unit));
		out.push_back(float(ev.index));
		out.push_back(ev.param);
		out.push_back(ev.distortion ? 1.0f : 0.0f);
	}
	return out;
}

Array BarSimNative::take_lua_effects() {
	Array rows;
	if (lua_host_ == nullptr) return rows;
	for (const barsim::lua::EffectEvent& ev : lua_host_.quiet()->TakeEffectEvents()) {
		Dictionary row;
		row["frame"] = ev.frame;
		row["name"] = String::utf8(ev.name.c_str());
		row["position"] = vec3_dict(ev.pos);
		row["direction"] = vec3_dict(ev.dir);
		row["radius"] = double(ev.radius);
		row["damage"] = double(ev.damage);
		rows.push_back(row);
	}
	return rows;
}

Array BarSimNative::nano_emitters() const {
	Array rows;
	if (!sim_) return rows;
	for (int id : sim_->UnitIds()) {
		const barsim::Unit* u = sim_->GetUnit(id);
		if (u == nullptr || u->def == nullptr) continue;
		barsim::Vec3 goal;
		float radius = 0.0f;
		const char* kind = nullptr;
		const int build = u->def->isFactory ? u->factory.curBuild : (u->def->isBuilder ? u->builder.curBuild : -1);
		if (build >= 0) {
			const barsim::Unit* target = sim_->GetUnit(build);
			if (target != nullptr) { goal = sim_->GetUnitMidPos(build); radius = target->radius * 0.5f; kind = "build"; }
		} else if (u->def->isBuilder && u->builder.curReclaimUnit >= 0) {
			const barsim::Unit* target = sim_->GetUnit(u->builder.curReclaimUnit);
			if (target != nullptr) { goal = sim_->GetUnitMidPos(u->builder.curReclaimUnit); radius = target->radius * 0.7f; kind = "reclaim"; }
		} else if (u->def->isBuilder && u->builder.curReclaimFeature >= 0) {
			const barsim::Feature* target = sim_->GetFeature(u->builder.curReclaimFeature);
			if (target != nullptr) { goal = target->pos; radius = target->radius * 0.7f; kind = "reclaim"; }
		}
		if (kind == nullptr) continue;
		Dictionary row;
		row["unit_id"] = u->id;
		row["team_id"] = u->team;
		row["kind"] = String(kind);
		row["target_position"] = vec3_dict(goal);
		row["target_radius"] = double(radius);
		PackedInt32Array pieces;
		for (const int piece : u->nanoPieces) pieces.push_back(piece);
		row["nano_pieces"] = pieces;
		rows.push_back(row);
	}
	return rows;
}

Dictionary BarSimNative::lua_eval(const String& code) {
	ahead_.Settle();
	ahead_.Touch();
	return lua_read(code);
}

Dictionary BarSimNative::lua_read(const String& code) const {
	Dictionary d;
	d["ok"] = false;
	d["result"] = String();
	if (lua_host_ == nullptr) return d;
	std::string result;
	d["ok"] = lua_host_.quiet()->RunString(to_std(code), result);
	d["result"] = String::utf8(result.c_str());
	return d;
}

Dictionary BarSimNative::lua_read_unsynced(const String& code) const {
	Dictionary d;
	d["ok"] = false;
	d["result"] = String();
	if (lua_host_ == nullptr || !lua_host_.quiet()->RunsUnsynced()) return d;
	std::string result;
	d["ok"] = lua_host_.quiet()->RunStringUnsynced(to_std(code), result);
	d["result"] = String::utf8(result.c_str());
	return d;
}

String BarSimNative::lua_weapon_effects(const String& vfs_dir, const String& lua_defs_dir) {
	return String(lua_def_effects(vfs_dir, lua_defs_dir).get("weapons", String()));
}

Dictionary BarSimNative::lua_def_effects(const String& vfs_dir, const String& lua_defs_dir) {
	Dictionary d;
	d["weapons"] = String();
	d["unit_sfx"] = String();
	d["error"] = String();
	if (!defs_loaded_) { error_ = "lua_def_effects needs load_defs_json first"; d["error"] = String::utf8(error_.c_str()); return d; }
	// A sim and a Lua state of their own: BAR's definition files draw from the
	// synced stream and set globals, which must not reach the match. Sims and
	// hosts are independent, so this may run while a match is alive.
	barsim::Sim scratch;
	barsim::DefTable defs = defs_;
	if (!scratch.Init(barsim::Map::Flat(16, 16, 0.0f), std::move(defs), error_)) { d["error"] = String::utf8(error_.c_str()); return d; }
	barsim::lua::HostConfig config;
	config.vfsDir = to_std(vfs_dir);
	config.luaDefsDir = to_std(lua_defs_dir);
	config.allGadgets = false;
	config.gadgets = {"unit_reclaim_fix"};   // the handler wants a list; this one does nothing here
	barsim::lua::LuaHost host;
	if (!host.Init(scratch, config, error_)) { d["error"] = String::utf8(error_.c_str()); return d; }
	static const char* const code =
		"local ok, units = pcall(VFS.Include, 'gamedata/unitdefs.lua')\n"
		"if not ok then error(units) end\n"
		"DEFS = {unitDefs = units}\n"
		"local ok2, weapons = pcall(VFS.Include, 'gamedata/weapondefs.lua')\n"
		"if not ok2 then error(weapons) end\n"
		"local lines = {}\n"
		"for name, def in pairs(weapons) do\n"
		"  if type(def) == 'table' and type(def.explosiongenerator) == 'string' then\n"
		"    lines[#lines + 1] = tostring(name):lower() .. '\\t' .. def.explosiongenerator\n"
		"  end\n"
		"end\n"
		"table.sort(lines)\n"
		"local sfx = {}\n"
		"for name, def in pairs(units) do\n"
		"  local types = type(def) == 'table' and def.sfxtypes\n"
		"  local gens = type(types) == 'table' and types.explosiongenerators\n"
		"  if type(gens) == 'table' then\n"
		"    local list = {}\n"
		"    for i = 1, 64 do\n"
		"      local g = gens[i]\n"
		"      if type(g) ~= 'string' then break end\n"
		"      list[#list + 1] = g\n"
		"    end\n"
		"    if #list > 0 then sfx[#sfx + 1] = tostring(name):lower() .. '\\t' .. table.concat(list, ',') end\n"
		"  end\n"
		"end\n"
		"table.sort(sfx)\n"
		"return table.concat(lines, '\\n') .. '\\n\\n' .. table.concat(sfx, '\\n')\n";
	std::string result;
	if (!host.RunString(code, result)) { error_ = "weapon definitions: " + result; d["error"] = String::utf8(error_.c_str()); return d; }
	error_.clear();
	const size_t split = result.find("\n\n");
	d["weapons"] = String::utf8(result.substr(0, split).c_str());
	if (split != std::string::npos) d["unit_sfx"] = String::utf8(result.substr(split + 2).c_str());
	return d;
}

Array BarSimNative::projectiles(int64_t ally_team) const {
	Array rows;
	if (!sim_) return rows;
	const bool hide = ally_team >= 0 && sim_->LosEnabled();
	const int at = int(ally_team);
	for (const barsim::Projectile& p : sim_->Projectiles()) {
		if (p.deleteMe) continue;
		if (hide && p.allyTeam != at && !sim_->IsPosInLos(p.pos, at) && !sim_->IsPosInLos(p.pos + p.speed, at)
		    && !(p.type == barsim::ProjectileType::BeamLaser && sim_->IsPosInLos(p.targetPos, at))) continue;
		Dictionary row;
		const bool piece = p.type == barsim::ProjectileType::Piece;
		const barsim::Unit* owner = sim_->GetUnit(p.ownerId);
		row["projectile_id"] = p.id;
		row["piece"] = piece;
		row["weapon"] = !piece;
		static const char* const type_names[] = {"piece", "explosive", "beam_laser", "laser", "missile", "fire_ball", "starburst", "lightning", "flame"};
		row["type"] = String(size_t(p.type) < sizeof type_names / sizeof type_names[0] ? type_names[size_t(p.type)] : "unknown");
		row["weapon_num"] = p.weaponNum;
		row["ttl"] = p.ttl;
		row["start_position"] = vec3_dict(p.startPos);
		row["target_position"] = vec3_dict(p.targetPos);
		row["target_unit_id"] = p.targetUnitId;
		row["cur_length"] = double(p.curLength);
		row["max_length"] = double(p.maxLength);
		row["intensity"] = double(p.intensity);
		row["weapon_def_id"] = piece ? -1 : p.weaponDef;
		row["owner_id"] = p.ownerId;
		row["owner_def_id"] = p.ownerDefId;
		row["team_id"] = owner != nullptr ? owner->team : -1;
		row["ally_team_id"] = p.allyTeam;
		row["position"] = vec3_dict(p.pos);
		row["velocity"] = vec3_dict(p.speed);
		row["direction"] = vec3_dict(p.dir);
		row["radius"] = double(p.radius);
		row["gravity"] = double(p.myGravity);
		row["age"] = p.age;
		row["piece_index"] = p.piece;
		// the same piece in the model's own (LocalModel) order, which is the order
		// the client's piece models are in; -1 once the owner's script is gone
		int model_piece = -1;
		if (piece) {
			const barsim::CUnitScript* script = sim_.quiet()->UnitScript(p.ownerId);
			if (script != nullptr) model_piece = script->ScriptToModel(p.piece);
		}
		row["model_piece_index"] = model_piece;
		row["spin_axis"] = vec3_dict(p.spinVec);
		row["explode_flags"] = p.explFlags;
		row["spin_angle"] = double(p.spinAngle);
		if (hide && p.allyTeam != at) {
			if (!unit_known(p.ownerId, at)) row["owner_id"] = -1;
			if (!unit_known(p.targetUnitId, at)) row["target_unit_id"] = -1;
		}
		rows.push_back(row);
	}
	return rows;
}

Array BarSimNative::take_combat_events() {
	ahead_.Settle();                      // (the step writes what is read here)
	collect_combat_events();
	Array rows;
	static const char* const names[] = {"explosion", "unit_damaged", "feature_damaged", "feature_created", "projectile_created",
	                                    "projectile_destroyed", "crater", "self_destruct", "piece_exploded", "weapon_fired", "beam_fired",
	                                    "script_sfx", "stockpile_changed", "shield_hit", "projectile_intercepted"};
	for (const barsim::CombatEvent& ev : combat_events_) {
		Dictionary row;
		row["type"] = String(size_t(ev.type) < sizeof names / sizeof names[0] ? names[size_t(ev.type)] : "unknown");
		row["frame"] = ev.frame;
		row["a"] = ev.a;
		row["b"] = ev.b;
		row["c"] = ev.c;
		row["weapon_def_id"] = ev.weaponDef;
		row["f"] = double(ev.f);
		row["g"] = double(ev.g);
		row["position"] = vec3_dict(ev.pos);
		row["direction"] = vec3_dict(ev.dir);
		row["target"] = vec3_dict(ev.target);
		rows.push_back(row);
	}
	combat_events_.clear();
	return rows;
}

namespace {

// compiled against a core with or without Sim::GetUnitStockpile
template <class SimT>
bool stockpile_of(const SimT& sim, int unit_id, int& count, int& queued, float& progress) {
	if constexpr (requires { sim.GetUnitStockpile(unit_id, count, queued, progress); }) {
		return sim.GetUnitStockpile(unit_id, count, queued, progress);
	} else {
		return false;
	}
}

}  // namespace

Dictionary BarSimNative::unit_stockpile(int64_t unit_id) const {
	Dictionary d;
	int count = 0, queued = 0;
	float progress = 0.0f;
	if (!sim_ || !stockpile_of(*sim_, int(unit_id), count, queued, progress)) return d;
	d["count"] = count;
	d["queued"] = queued;
	d["progress"] = double(progress);
	return d;
}

// ---- line of sight ----

bool BarSimNative::enable_los(const String& sensor_defs_json, int64_t num_ally_teams) {
	if (!sim_ || lua_host_ != nullptr || sim_->UnitCount() > 0 || num_ally_teams < 1 || num_ally_teams > 256) {
		error_ = "enable_los goes after init and before lua_start and any unit";
		return false;
	}
	const std::string text = to_std(sensor_defs_json);
	barsim::Json root;
	if (!barsim::Json::Parse(text, root, error_)) return false;
	const barsim::Json& rules = root["modRules"];
	if (!rules.IsObject()) { error_ = "sensor definitions without modRules"; return false; }
	barsim::LosConfig config;
	config.losMipLevel = rules.Int("losMipLevel", 3);
	config.airMipLevel = rules.Int("airMipLevel", 4);
	config.radarMipLevel = rules.Int("radarMipLevel", 3);
	config.requireSonarUnderWater = rules.Bool("requireSonarUnderWater", true);
	config.alwaysVisibleOverridesCloaked = rules.Bool("alwaysVisibleOverridesCloaked", false);
	config.decloakRequiresLineOfSight = rules.Bool("decloakRequiresLineOfSight", false);
	config.separateJammers = rules.Bool("separateJammers", true);
	config.numAllyTeams = int(num_ally_teams);
	if (!sim_->LoadSensorDefsJsonText(text, error_)) return false;
	if (!sim_->EnableLos(config)) { error_ = "line of sight could not be switched on"; return false; }
	error_.clear();
	return true;
}

bool BarSimNative::los_enabled() const { return sim_ && sim_->LosEnabled(); }

bool BarSimNative::set_global_los(int64_t ally_team, bool on) { return sim_ && sim_->SetGlobalLos(int(ally_team), on); }

Dictionary BarSimNative::los_grid_info() const {
	Dictionary d;
	int width = 0, height = 0, square = 0;
	if (!sim_ || !sim_->LosGridSize(width, height, square)) return d;
	d["width"] = width;
	d["height"] = height;
	d["square_elmos"] = square;
	return d;
}

int64_t BarSimNative::los_grid_revision(int64_t ally_team) const { return sim_ ? int64_t(sim_->LosGridRevision(int(ally_team))) : 0; }

PackedByteArray BarSimNative::los_grid_rgba(int64_t ally_team) const {
	PackedByteArray out;
	std::vector<uint8_t> bits;
	int width = 0, height = 0;
	if (!sim_ || !sim_->GetLosGrid(int(ally_team), bits, width, height)) return out;
	out.resize(int64_t(bits.size()) * 4);
	uint8_t* to = out.ptrw();
	for (size_t i = 0; i < bits.size(); ++i) {
		to[i * 4 + 0] = (bits[i] & barsim::Sim::LOS_GRID_LOS) ? 255 : 0;
		to[i * 4 + 1] = (bits[i] & barsim::Sim::LOS_GRID_RADAR) ? 255 : 0;
		to[i * 4 + 2] = (bits[i] & barsim::Sim::LOS_GRID_AIRLOS) ? 255 : 0;
		to[i * 4 + 3] = (bits[i] & barsim::Sim::LOS_GRID_JAMMED) ? 255 : 0;
	}
	return out;
}

PackedByteArray BarSimNative::mix_bytes(const PackedByteArray& from, const PackedByteArray& to, double amount) const {
	if (from.size() != to.size()) return to;
	PackedByteArray out;
	out.resize(from.size());
	const uint8_t* a = from.ptr();
	const uint8_t* b = to.ptr();
	uint8_t* o = out.ptrw();
	const int w = std::clamp(int(amount * 256.0 + 0.5), 0, 256);
	for (int64_t i = 0; i < from.size(); ++i) o[i] = uint8_t(int(a[i]) + (int(b[i]) - int(a[i])) * w / 256);
	return out;
}

bool BarSimNative::is_pos_in_los(double x, double y, double z, int64_t ally_team) const {
	return sim_ && (!sim_->LosEnabled() || sim_->IsPosInLos(barsim::Vec3(float(x), float(y), float(z)), int(ally_team)));
}

bool BarSimNative::is_pos_in_air_los(double x, double y, double z, int64_t ally_team) const {
	return sim_ && (!sim_->LosEnabled() || sim_->IsPosInAirLos(barsim::Vec3(float(x), float(y), float(z)), int(ally_team)));
}

bool BarSimNative::unit_known(int unit_id, int ally_team) const {
	barsim::Sim::UnitVisibility vis;
	return sim_ && sim_->GetUnitVisibility(unit_id, ally_team, vis) && (vis.inLos || vis.inRadar);
}

Dictionary BarSimNative::unit_visibility(int64_t unit_id, int64_t ally_team) const {
	Dictionary d;
	barsim::Sim::UnitVisibility vis;
	if (!sim_ || !sim_->GetUnitVisibility(int(unit_id), int(ally_team), vis)) return d;
	d["in_los"] = vis.inLos;
	d["in_radar"] = vis.inRadar;
	d["prev_los"] = vis.prevLos;
	d["cont_radar"] = vis.contRadar;
	d["typed"] = vis.typed;
	d["ghost"] = vis.ghost;
	d["cloaked"] = vis.cloaked;
	d["position"] = vec3_dict(vis.pos);
	return d;
}

Array BarSimNative::take_los_events() {
	ahead_.Settle();                      // (the step writes what is read here)
	collect_combat_events();
	Array rows;
	static const char* const names[] = {"entered_los", "left_los", "entered_radar", "left_radar", "cloaked", "decloaked", "seismic_ping"};
	for (const barsim::LosEvent& ev : los_events_) {
		Dictionary row;
		row["type"] = String(names[size_t(ev.type) < 7 ? size_t(ev.type) : 0]);
		row["frame"] = ev.frame;
		row["unit_id"] = ev.unit;
		row["ally_team_id"] = ev.allyTeam;
		row["position"] = vec3_dict(ev.pos);
		row["strength"] = double(ev.strength);
		rows.push_back(row);
	}
	los_events_.clear();
	return rows;
}

Array BarSimNative::known_units(int64_t ally_team) {
	using V = barsim_godot::UnitView;
	if (!sim_) return Array();
	take_units(int(ally_team));
	const barsim_godot::UnitsView &view = units_.told, &before = units_.next;
	const bool los = view.los;
	if (!view.same_members) {
		// A casualty reorders survivors. Copy their existing dictionary handles
		// directly instead of allocating and discarding three per survivor.
		std::vector<UnitRow> rows;
		rows.reserve(view.units.size());
		for (const V& unit : view.units) {
			if (unit.row_kept) rows.push_back(unit_rows_[size_t(before.place[size_t(unit.id)])]);
			else rows.emplace_back();
		}
		unit_rows_ = std::move(rows);
		rows_ = Array();
		rows_.resize(int64_t(view.units.size()));
	}
	for (const int id : view.removed) rows_index_.erase(id);
	const RowKeys& k = row_keys();
	for (const int32_t at : view.rows) {
		const V& v = view.units[size_t(at)];
		UnitRow& kept = unit_rows_[size_t(at)];
		if (!v.row_kept) {
			kept.row = new_unit_row(v, los);
			kept.position = kept.row[k.position];
			kept.velocity = v.sight == 1 ? Dictionary(kept.row[k.velocity]) : Dictionary();
			find_slots(kept);
			rows_index_[v.id] = kept.row;
			if (view.same_members) rows_[int64_t(at)] = kept.row;
		} else {
			update_unit_row(kept, v, v.sight == 1 && (!los || v.allied));
			if ((v.fields & V::CLOAKED) && los && v.allied) kept.row[k.cloaked] = (v.bits & V::HIDDEN) != 0;
		}
	}
	if (!view.same_members)
		for (size_t i = 0; i < unit_rows_.size(); ++i) rows_[int64_t(i)] = unit_rows_[i].row;
	if (!view.same_contacts) {
		rows_contacts_ = Array();
		for (const int32_t at : view.contacts) rows_contacts_.push_back(unit_rows_[size_t(at)].row);
	}
	if (!view.same_sides) {
		own_rows_.clear();
		++sides_;
	}
	if (!view.same_ghosts) ghost_rows_known_ = false;
	return rows_;
}

// Whether a Dictionary's values stay where they are while others come and go: the
// engine keeps each in a node of its own. (Where it did not, rows are written by key.)
bool BarSimNative::steady_slots() {
	static const bool steady = [] {
		Dictionary d;
		std::vector<Variant*> at;
		for (int i = 0; i < 40; ++i) {
			d[i] = double(i);
			at.push_back(&d[i]);
		}
		for (int i = 40; i < 400; ++i) d[i] = double(i);
		for (int i = 40; i < 400; ++i) d.erase(i);
		for (int i = 0; i < 40; ++i)
			if (&d[i] != at[size_t(i)] || double(*at[size_t(i)]) != double(i)) return false;
		return std::getenv("BAR_ROWS_BY_KEY") == nullptr;
	}();
	return steady;
}

void BarSimNative::find_slots(UnitRow& kept) const {
	std::fill(std::begin(kept.slots), std::end(kept.slots), nullptr);
	if (!steady_slots()) return;
	const RowKeys& k = row_keys();
	using R = UnitRow;
	const Variant* names[] = {&k.x, &k.y, &k.z};
	const bool whole = !kept.velocity.is_empty();
	for (int i = 0; i < 3; ++i) {
		kept.slots[R::PX + i] = &kept.position[*names[i]];
		if (whole) kept.slots[R::VX + i] = &kept.velocity[*names[i]];
	}
	if (!whole) return;
	kept.slots[R::HEADING] = &kept.row[k.heading];
	kept.slots[R::RADIANS] = &kept.row[k.heading_radians];
	kept.slots[R::SPEED] = &kept.row[k.speed];
	kept.slots[R::HEALTH] = &kept.row[k.health];
}

Array BarSimNative::own_rows(int64_t team) {
	const auto found = own_rows_.find(int(team));
	if (found != own_rows_.end()) return found->second;
	Array rows;
	const barsim_godot::UnitsView& view = units_.told;
	for (size_t i = 0; i < view.units.size() && i < unit_rows_.size(); ++i) {
		const barsim_godot::UnitView& v = view.units[i];
		if (v.sight == 1 && v.team == int(team) && !(v.bits & barsim_godot::UnitView::DEAD)) rows.push_back(unit_rows_[i].row);
	}
	own_rows_[int(team)] = rows;
	return rows;
}

Dictionary BarSimNative::unit_icon_rows(bool in_sight, const Dictionary& table, const Dictionary& colors, double lift, double width, int64_t capacity) const {
	using V = barsim_godot::UnitView;
	Dictionary result;
	const barsim_godot::UnitsView& view = units_.told;
	struct Icon { bool known = false; Vector2 at; };
	std::map<int, Icon> icons;
	std::map<int, Color> tints;
	PackedInt32Array unknown_defs, unknown_teams, all, ids;
	PackedFloat32Array px, buffer;
	int64_t count = 0;
	const int64_t most = in_sight ? int64_t(view.units.size()) : int64_t(view.contacts.size());
	buffer.resize(std::max<int64_t>(most, 1) * 20);
	float* out = buffer.ptrw();
	for (int64_t n = 0; n < most; ++n) {
		const V& v = view.units[in_sight ? size_t(n) : size_t(view.contacts[size_t(n)])];
		const bool contact = v.sight != 1;
		if ((!contact && !in_sight) || v.def < 0) continue;
		Icon& icon = icons[v.def];
		if (!icon.known) {
			icon.known = true;
			icon.at = Vector2(-1, 1);
			const Variant held = table.get(v.def, Variant());
			if (held.get_type() == Variant::VECTOR2) icon.at = held;
			else unknown_defs.push_back(v.def);
		}
		if (icon.at.x < 0) continue;
		auto tint = tints.find(v.team);
		if (tint == tints.end()) {
			const Variant held = colors.get(v.team, Variant());
			if (held.get_type() != Variant::COLOR) unknown_teams.push_back(v.team);
			tint = tints.emplace(v.team, held.get_type() == Variant::COLOR ? Color(held) : Color()).first;
		}
		const float row[20] = {1, 0, 0, v.pos.x, 0, 1, 0, float(double(v.pos.y) + lift), 0, 0, 1, v.pos.z,
		                       tint->second.r, tint->second.g, tint->second.b, contact ? 1.0f : 0.0f, float(icon.at.x), float(icon.at.y), 0, 0};
		std::copy(row, row + 20, out + count * 20);
		++count;
		all.push_back(contact ? -1 : v.id);
		if (contact) continue;
		ids.push_back(v.id);
		px.push_back(float(width * icon.at.y));
	}
	if (!unknown_defs.is_empty() || !unknown_teams.is_empty()) {
		// (a unit whose icon is not known yet may be of a team that is not either)
		for (const V& v : view.units)
			if (!colors.has(v.team) && !unknown_teams.has(v.team)) unknown_teams.push_back(v.team);
		result["unknown_defs"] = unknown_defs;
		result["unknown_teams"] = unknown_teams;
		return result;
	}
	if (capacity < count) capacity = std::max<int64_t>(count, 64);
	const int64_t filled = count * 20;
	buffer.resize(count > 0 ? capacity * 20 : 0);
	if (count > 0) std::fill(buffer.ptrw() + filled, buffer.ptrw() + capacity * 20, 0.0f);
	result["count"] = count;
	result["buffer"] = buffer;
	result["all"] = all;
	result["ids"] = ids;
	result["px"] = px;
	return result;
}

Dictionary BarSimNative::unit_map_quads(const Dictionary& options) const {
	using V = barsim_godot::UnitView;
	const Vector2 map = options.get("map", Vector2(1, 1));
	const Rect2 rect = options.get("rect", Rect2());
	const Dictionary icons = options.get("icons", Dictionary()), colors = options.get("colors", Dictionary());
	const PackedInt32Array chosen = options.get("selected", PackedInt32Array());
	const Color chosen_color = options.get("selected_color", Color(1, 1, 1, 1));
	const int team = int(options.get("team", -1));
	std::vector<int32_t> selected(chosen.ptr(), chosen.ptr() + chosen.size());
	std::sort(selected.begin(), selected.end());
	struct Icon { Rect2 region; float extent = 0; };
	std::map<int, Icon> known;
	std::map<int, Color> tints;
	PackedInt32Array unknown_defs, unknown_teams;
	Array runs;
	const size_t most = units_.told.units.size();
	std::vector<float> at_rects;           // where, and of the atlas what: x, y, width, height each
	std::vector<Color> at_colors;
	at_rects.reserve(most * 8);
	at_colors.reserve(most);
	const auto close = [&] {
		if (at_colors.empty()) return;
		PackedFloat32Array r;
		PackedColorArray c;
		r.resize(int64_t(at_rects.size()));
		c.resize(int64_t(at_colors.size()));
		std::copy(at_rects.begin(), at_rects.end(), r.ptrw());
		std::copy(at_colors.begin(), at_colors.end(), c.ptrw());
		Dictionary run;
		run["rects"] = r;
		run["colors"] = c;
		runs.push_back(run);
		at_rects.clear();
		at_colors.clear();
	};
	for (const V& v : units_.told.units) {
		const Vector2 xz(v.pos.x, v.pos.z);
		if (!(xz.x >= 0 && xz.y >= 0 && xz.x <= map.x && xz.y <= map.y)) continue;
		const bool contact = v.sight != 1;
		const bool own = !contact && team >= 0 && v.team == team;
		const bool picked = own && std::binary_search(selected.begin(), selected.end(), v.id);
		const int def = !contact || v.sight == 3 ? v.def : -1;
		Icon icon;
		if (def >= 0) {
			auto it = known.find(def);
			if (it == known.end()) {
				const Variant held = icons.get(def, Variant());
				if (held.get_type() != Variant::ARRAY) unknown_defs.push_back(def);
				else if (Array(held).size() == 2) {
					icon.region = Array(held)[0];
					icon.extent = float(double(Array(held)[1]));
				}
				it = known.emplace(def, icon).first;
			}
			icon = it->second;
		}
		if (icon.extent <= 0.0f) {
			close();
			Dictionary plain, told;
			told["kind"] = contact ? "radar" : (own ? "own" : "other_los");
			told["xz"] = xz;
			told["selected"] = picked;
			if (!contact || def >= 0) {
				told["def"] = def;
				told["team"] = v.team;
			}
			plain["plain"] = told;
			runs.push_back(plain);
			continue;
		}
		auto color = tints.find(v.team);
		if (color == tints.end()) {
			const Variant held = colors.get(v.team, Variant());
			if (held.get_type() != Variant::COLOR) unknown_teams.push_back(v.team);
			color = tints.emplace(v.team, held.get_type() == Variant::COLOR ? Color(held) : Color()).first;
		}
		const Vector2 extent = Vector2(icon.extent, icon.extent);
		const Vector2 a = rect.position + xz / map * rect.size - extent * 0.5f;
		const Rect2& from = icon.region;
		for (const real_t n : {a.x, a.y, extent.x, extent.y, from.position.x, from.position.y, from.size.x, from.size.y}) at_rects.push_back(float(n));
		at_colors.push_back(picked ? chosen_color : color->second);
	}
	Dictionary result;
	if (!unknown_defs.is_empty() || !unknown_teams.is_empty()) {
		for (const V& v : units_.told.units)
			if (!colors.has(v.team) && !unknown_teams.has(v.team)) unknown_teams.push_back(v.team);
		result["unknown_defs"] = unknown_defs;
		result["unknown_teams"] = unknown_teams;
		return result;
	}
	close();
	result["runs"] = runs;
	return result;
}

void BarSimNative::draw_quads(const RID& canvas_item, const RID& atlas, const PackedFloat32Array& rects, const PackedColorArray& colors) {
	RenderingServer* server = RenderingServer::get_singleton();
	const float* r = rects.ptr();
	if (server == nullptr || rects.size() < colors.size() * 8) return;
	for (int64_t i = 0; i < colors.size(); ++i, r += 8)
		server->canvas_item_add_texture_rect_region(canvas_item, Rect2(r[0], r[1], r[2], r[3]), atlas, Rect2(r[4], r[5], r[6], r[7]), colors[i]);
}

PackedStringArray BarSimNative::verify_published() const {
	PackedStringArray said;
	if (!sim_) return said;
	std::vector<std::string> lines;
	barsim_godot::UnitsView never, anew;
	const barsim_godot::UnitsView& told = units_.told;
	barsim_godot::MakeUnits(*sim_.quiet(), told.ally_team, unit_generations_, never, anew);
	barsim_godot::CompareUnits(told, anew, 32, lines);
	for (const std::string& line : lines) said.push_back(String::utf8(line.c_str()));
	const auto say = [&](const String& text) { if (said.size() < 32) said.push_back(text); };
	if (size_t(rows_.size()) != anew.units.size() || size_t(rows_index_.size()) != anew.units.size()) say("number of rows");
	Array contacts;
	std::map<int, Array> own;
	for (size_t i = 0; i < anew.units.size() && i < size_t(rows_.size()); ++i) {
		const barsim_godot::UnitView& v = anew.units[i];
		const Dictionary row = rows_[int64_t(i)], fresh = new_unit_row(v, anew.los);
		if (row != fresh) say(vformat("row of unit %d", v.id));
		const Variant index = rows_index_.get(v.id, Variant());
		if (index.get_type() != Variant::DICTIONARY || Dictionary(index) != row) say(vformat("index of unit %d", v.id));
		if (v.sight != 1 || (anew.los && v.allied && (v.bits & barsim_godot::UnitView::HIDDEN))) contacts.push_back(fresh);
		if (v.sight == 1 && !(v.bits & barsim_godot::UnitView::DEAD)) own[v.team].push_back(fresh);
	}
	if (rows_contacts_ != contacts) say("contacts");
	for (const auto& kv : own_rows_)
		if (kv.second != own[kv.first]) say(vformat("own rows of team %d", kv.first));
	if (ghost_rows_known_ && ghost_rows_ != make_ghost_rows()) say("ghosts");
	verify_rigs(said);
	return said;
}

bool BarSimNative::spoil_published(const String& what) {
	if (unit_rows_.empty()) return false;
	if (what == "row") {
		unit_rows_.back().row[row_keys().max_health] = -1.0;
	} else if (what == "position") {
		unit_rows_[0].position[row_keys().x] = -1.0;
	} else if (what == "told") {
		units_.told.units[0].velocity.x += 1.0f;
	} else if (what == "own") {
		for (auto& kv : own_rows_)
			if (!kv.second.is_empty()) { kv.second.pop_back(); return true; }
		return false;
	} else if (what == "contacts") {
		if (!rows_contacts_.is_empty() && Dictionary(rows_contacts_.back()).is_empty()) rows_contacts_.pop_back();   // (again: mended)
		else rows_contacts_.push_back(Dictionary());
	} else if (what == "ghosts") {
		if (!ghost_rows_known_) return false;
		if (!ghost_rows_.is_empty() && Dictionary(ghost_rows_.back()).is_empty()) ghost_rows_.pop_back();
		else ghost_rows_.push_back(Dictionary());
	} else {
		return spoil_rigs(what);
	}
	return true;
}

Array BarSimNative::known_units_anew(int64_t ally_team) const {
	Array rows;
	if (!sim_) return rows;
	barsim_godot::UnitsView never, view;
	barsim_godot::MakeUnits(*sim_.quiet(), int(ally_team), unit_generations_, never, view);
	for (const barsim_godot::UnitView& v : view.units) rows.push_back(new_unit_row(v, view.los));
	return rows;
}

PackedInt32Array BarSimNative::self_destructing() const { return ints(units_.told.self_d); }

// The units stunned now (paralysed past their health): FX-21 draws them crackling.
PackedInt32Array BarSimNative::stunned_units() const {
	PackedInt32Array ids;
	if (!sim_) return ids;
	for (int id : sim_->UnitIds()) {
		const barsim::Unit* u = sim_->GetUnit(id);
		if (u != nullptr && u->stunned && !u->isDead) ids.push_back(id);
	}
	return ids;
}

Dictionary BarSimNative::unit_changes() const {
	Dictionary result;
	result["serial"] = int64_t(units_.told.serial);
	result["changed"] = ints(units_.told.changed);
	result["removed"] = ints(units_.told.removed);
	result["index"] = rows_index_;
	result["hurt"] = ints(units_.told.hurt);        // of `changed`: whose health alone did
	result["contacts"] = rows_contacts_;   // the rows of radar contacts and of own cloaked units
	return result;
}

// (the same Array until one of them comes, goes or is told of anew)
Array BarSimNative::ghosts() {
	if (!ghost_rows_known_) {
		ghost_rows_ = make_ghost_rows();
		ghost_rows_known_ = true;
	}
	return ghost_rows_;
}

Array BarSimNative::make_ghost_rows() const {
	Array rows;
	for (const auto& kv : units_.told.ghosts) {
		const barsim_godot::GhostView& ghost = kv.second;
		if (!ghost.shown) continue;
		Dictionary row;
		row["ghost_key"] = int64_t(kv.first.first) * 1000000 + kv.first.second;
		row["unit_def_id"] = ghost.def;
		row["team_id"] = ghost.team;
		row["position"] = vec3_dict(ghost.pos);
		row["heading_radians"] = double(ghost.heading) * 3.14159265358979323846 / 32768.0;
		row["build_progress"] = double(ghost.build);
		rows.push_back(row);
	}
	return rows;
}

bool BarSimNative::add_unit_damage(int64_t unit_id, double damage, int64_t attacker_id) {
	if (!sim_ || !sim_->AddUnitDamage(int(unit_id), float(damage), 0, int(attacker_id))) return false;
	drain_events();
	collect_combat_events();
	return true;
}

bool BarSimNative::set_unit_health(int64_t unit_id, double health) {
	return sim_ && sim_->SetUnitHealth(int(unit_id), float(health));
}

Dictionary BarSimNative::weapon_def(int64_t engine_id) const {
	Dictionary d;
	const barsim::WeaponDef* wd = defs_.combat.WeaponDefById(int(engine_id));
	if (wd == nullptr) return d;
	d["id"] = wd->id;
	d["name"] = String::utf8(wd->name.c_str());
	d["type"] = String::utf8(wd->typeName.c_str());
	d["damage_area_of_effect"] = double(wd->damageAreaOfEffect);
	return d;
}

Dictionary BarSimNative::game_result() const {
	Dictionary d;
	PackedInt32Array winners;
	Array deaths;
	d["over"] = false;
	d["frame"] = -1;
	if (sim_) {
		const barsim::Sim::GameResult& result = sim_->GetGameResult();
		d["over"] = result.over;
		d["frame"] = result.frame;
		for (int ally : result.winningAllyTeams) winners.push_back(ally);
		for (const barsim::Sim::TeamDeath& death : result.teamDeaths) {
			Dictionary row;
			row["team"] = death.team;
			row["frame"] = death.frame;
			deaths.push_back(row);
		}
	}
	d["winning_ally_teams"] = winners;
	d["team_deaths"] = deaths;
	return d;
}

Array BarSimNative::unit_weapons(int64_t unit_id) const {
	Array rows;
	const barsim::Unit* u = sim_ ? sim_->GetUnit(int(unit_id)) : nullptr;
	if (u == nullptr) return rows;
	static const char* const target_types[] = {"none", "unit", "pos", "intercept"};
	for (size_t i = 0; i < u->weapons.size(); ++i) {
		const barsim::Weapon& w = u->weapons[i];
		Dictionary row;
		row["weapon_num"] = int64_t(i);
		row["weapon_def_id"] = (w.def >= 0 && size_t(w.def) < defs_.combat.weaponDefs.size()) ? defs_.combat.weaponDefs[size_t(w.def)].id : -1;
		row["range"] = double(w.range);
		row["reload_frame"] = w.reloadStatus;
		row["target_type"] = String(target_types[size_t(w.currentTarget.type) & 3]);
		row["target_unit_id"] = w.currentTarget.type == barsim::WeaponTarget::Unit ? w.currentTarget.unitId : -1;
		row["target_position"] = vec3_dict(w.currentTargetPos);
		row["user_target"] = w.currentTarget.isUserTarget;
		row["salvo_left"] = w.salvoLeft;
		bool shield_enabled = false;
		float shield_power = 0.0f;
		if (sim_->GetUnitShieldState(u->id, int(i), shield_enabled, shield_power)) row["shield_power"] = double(shield_power);
		row["unported_salvos"] = int64_t(w.unportedSalvos);
		rows.push_back(row);
	}
	return rows;
}

Array BarSimNative::take_ai_messages() {
	ahead_.Settle();
	Array rows;
	for (const auto& [frame, message] : ai_messages_) {
		PackedByteArray bytes;
		bytes.resize(int64_t(message.size()));
		if (!message.empty()) std::memcpy(bytes.ptrw(), message.data(), message.size());
		Array row;
		row.push_back(frame);
		row.push_back(bytes);
		rows.push_back(row);
	}
	ai_messages_.clear();
	return rows;
}

void BarSimNative::finish_ai_catch_up() {
	ahead_.Settle();
	ai_catch_up_ = false;
	ai_packets_catch_up_ = false;
}

bool BarSimNative::replay_ai_message(const PackedByteArray& bytes) {
	ahead_.Settle();
	if (lua_host_ == nullptr || size_t(bytes.size()) > MAX_AI_MESSAGE) return false;
	std::string message;
	if (!bytes.is_empty()) message.assign(reinterpret_cast<const char*>(bytes.ptr()), size_t(bytes.size()));
	lua_host_->SendLuaRulesMsg(message, 0);
	return true;
}

bool BarSimNative::runs_local_ai() const {
	ahead_.Settle();
	return ai_controller_;
}

bool BarSimNative::send_lua_rules_msg(const String& message) {
	if (lua_host_ == nullptr) return false;
	lua_host_->SendLuaRulesMsg(to_std(message));
	return true;
}

int64_t BarSimNative::command_descs_revision() const {
	return lua_host_ == nullptr ? 0 : int64_t(lua_host_->CommandDescriptionsRevision());
}

Array BarSimNative::unit_command_descs(int64_t unit_id) const {
	Array rows;
	std::vector<barsim::lua::CommandDescription> list;
	if (lua_host_ == nullptr || !lua_host_->UnitCommandDescriptions(int(unit_id), list)) return rows;
	for (const barsim::lua::CommandDescription& c : list) {
		Dictionary d;
		d["command_id"] = c.id;
		d["command_type"] = c.type;
		d["name"] = String::utf8(c.name.c_str());
		d["action"] = String::utf8(c.action.c_str());
		d["cursor"] = String::utf8(c.cursor.c_str());
		d["texture"] = String::utf8(c.texture.c_str());
		d["tooltip"] = String::utf8(c.tooltip.c_str());
		d["queueing"] = c.queueing;
		d["hidden"] = c.hidden;
		d["disabled"] = c.disabled;
		d["show_unique"] = c.showUnique;
		d["only_texture"] = c.onlyTexture;
		PackedStringArray params;
		for (const std::string& p : c.params) params.push_back(String::utf8(p.c_str()));
		d["params"] = params;
		rows.push_back(d);
	}
	return rows;
}

bool BarSimNative::give_unit(int64_t unit_id, int64_t to_team) {
	if (!sim_ || sim_->GetUnit(int(unit_id)) == nullptr || sim_->GetTeam(int(to_team)) == nullptr) return false;
	return sim_->ChangeUnitTeam(int(unit_id), int(to_team), false);
}

int64_t BarSimNative::take(int64_t team) {
	if (!sim_ || sim_->GetTeam(int(team)) == nullptr) return 0;
	ahead_.Settle();
	barsim::PlayerActionHost host;          // (no one else is here)
	barsim::PlayerAction a;
	a.kind = barsim::PlayerAction::Kind::Take;
	return barsim::ApplyAction(*sim_, host, 0, int(team), a);
}

bool BarSimNative::resign() {
	if (lua_host_ == nullptr) return false;
	lua_host_->PlayerResigned();
	return true;
}

Dictionary BarSimNative::share_resources(int64_t from_team, int64_t to_team, double metal, double energy) {
	Dictionary d;
	d["metal"] = 0.0;
	d["energy"] = 0.0;
	if (lua_host_ == nullptr) return d;
	const barsim::SResourcePack moved = lua_host_->ShareResources(int(from_team), int(to_team), float(metal), float(energy));
	d["metal"] = double(moved.metal);
	d["energy"] = double(moved.energy);
	return d;
}

bool BarSimNative::set_share_level(int64_t team, double metal_level, double energy_level) {
	if (lua_host_ == nullptr) return false;
	lua_host_->SetShareLevel(int(team), float(metal_level), float(energy_level));
	return true;
}

// ---------------------------------------------------------------------------
// BAR's multipliers (barsim_lua/multiplied_defs.h)

Dictionary BarSimNative::make_multiplied_defs(const Dictionary& spec) {
	const auto text = [&](const char* key) { return std::string(String(spec.get(key, "")).utf8().get_data()); };
	const auto options = [&](const char* key) {
		std::map<std::string, std::string> out;
		const Dictionary given = spec.get(key, Dictionary());
		const Array keys = given.keys();
		for (int64_t i = 0; i < keys.size(); i++) {
			out[std::string(String(keys[i]).utf8().get_data())] = std::string(String(given[keys[i]]).utf8().get_data());
		}
		return out;
	};
	barsim::lua::MultipliedDefsSpec made;
	made.vfsDir = text("vfs_dir");
	made.dataDir = text("data_dir");
	made.luaDir = text("lua_dir");
	made.outDir = text("out_dir");
	made.aiDefExport = text("ai_def_export");
	made.baseModOptions = options("base_mod_options");
	made.modOptions = options("mod_options");
	barsim::lua::MultipliedDefsReport report;
	std::string error;
	const bool ok = barsim::lua::MakeMultipliedDefs(made, report, error);
	Dictionary result;
	result["ok"] = ok;
	result["error"] = String::utf8(error.c_str());
	result["checked"] = int64_t(report.checkedFields);
	result["changed"] = int64_t(report.changedFields);
	PackedStringArray mismatches;
	for (size_t i = 0; i < report.mismatches.size() && i < 20; i++) mismatches.push_back(String::utf8(report.mismatches[i].c_str()));
	result["mismatches"] = mismatches;
	return result;
}

}  // namespace godot
