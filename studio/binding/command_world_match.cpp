#include "command_world_match.h"
#include <godot_cpp/classes/box_mesh.hpp>
#include <godot_cpp/classes/cylinder_mesh.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <algorithm>
#include <cmath>

using namespace godot;
extern "C" size_t command_world_route(const float *, int32_t *);

namespace {
// One terrain metre is one simulation square (eight native units).
Vector2 simulation(Vector2 p) {
	return (p + Vector2(128, 128)) * 8;
}
Vector2 editor(Vector3 p) {
	return Vector2(p.x, p.z) / 8 - Vector2(128, 128);
}
Color team_colour(int team) {
	return team == 0 ? Color(0.05, 0.65, 1) : team == 1 ? Color(1, 0.18, 0.11) : Color(1, 0.76, 0.12);
}
void tint(MeshInstance3D *node, Color colour, bool lit = false) {
	Ref<StandardMaterial3D> mat;
	mat.instantiate();
	mat->set_albedo(colour);
	if (!lit)
		mat->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
	node->set_material_override(mat);
}
MeshInstance3D *block(Node3D *parent, Vector3 at, Vector3 size, Color colour, bool lit = true) {
	auto *node = memnew(MeshInstance3D);
	Ref<BoxMesh> mesh;
	mesh.instantiate();
	mesh->set_size(size);
	node->set_mesh(mesh);
	node->set_position(at);
	tint(node, colour, lit);
	parent->add_child(node);
	return node;
}
MeshInstance3D *disc(Node3D *parent, float radius, Color colour) {
	Ref<CylinderMesh> mesh;
	mesh.instantiate();
	mesh->set_top_radius(radius);
	mesh->set_bottom_radius(radius);
	mesh->set_height(0.11);
	auto *node = memnew(MeshInstance3D);
	node->set_mesh(mesh);
	node->set_position(Vector3(0, 0.22, 0));
	tint(node, colour);
	parent->add_child(node);
	return node;
}
} // namespace

int CommandWorldMatch::spawn(int team, bool base, Vector2 at) {
	int id = battle->add_unit(base ? "hq" : "tank", team, simulation(at), team ? 270 : 90);
	if (id < 0)
		return -1;
	auto &p = pieces[id];
	p.node = memnew(Node3D);
	root->add_child(p.node);
	p.team = team;
	p.at = at;
	p.base = base;
	const Color paint = team_colour(team), iron(0.10, 0.14, 0.18);
	if (base) {
		block(p.node, {0, 1, 0}, {5, 2.5, 5}, iron);
		block(p.node, {0, 2.7, 0}, {4.5, 1, 4.5}, paint);
		block(p.node, {0, 4, 0}, {2, 2, 2}, iron);
		block(p.node, {0, 5.3, 0}, {2.2, 0.65, 2.2}, paint, false);
		for (int i : {-1, 1})
			block(p.node, {i * 2.f, 3, 0}, {0.5, 5, 0.55}, paint, false);
	} else {
		for (int i : {-1, 1})
			block(p.node, {i * 0.92f, 0.55, 0}, {0.55, 0.92, 3.4}, iron);
		block(p.node, {0, 1, 0}, {1.7, 0.85, 3.1}, paint);
		p.turret = memnew(Node3D);
		p.node->add_child(p.turret);
		block(p.turret, {0, 1.65, 0}, {1.55, 0.7, 1.6}, paint, false);
		block(p.turret, {0, 1.72, 1.45}, {0.32, 0.32, 2.0}, iron);
		p.flash = block(p.turret, {0, 1.72, 2.65}, {0.65, 0.65, 0.65}, Color(1, 0.9, 0.28), false);
		p.flash->hide();
		p.ring = disc(p.node, 1.85, Color(0.37, 1, 0.76));
		p.ring->hide();
		++units[team];
	}
	p.bar = block(p.node, {0, base ? 6.5f : 3.4f, 0}, {base ? 7.f : 3.6f, 0.35, 0.65}, paint, false);
	return id;
}

bool CommandWorldMatch::connected(const PackedFloat32Array &height) {
	std::vector<int32_t> xy(65 * 65 * 2);
	return height.size() == 257 * 257 && command_world_route(height.ptr(), xy.data()) > 0;
}

bool CommandWorldMatch::start(CommandMap *map, const PackedFloat32Array &height) {
	if (active() || height.size() != 257 * 257)
		return false;
	std::vector<int32_t> xy(65 * 65 * 2);
	const size_t n = command_world_route(height.ptr(), xy.data());
	if (!n)
		return false;
	PackedFloat32Array scaled = height;
	float *samples = scaled.ptrw();
	for (int i = 0; i < scaled.size(); ++i)
		samples[i] *= 8;
	Dictionary config, tank, gun, base;
	tank["name"] = "tank";
	tank["speed"] = 78;
	tank["health"] = 390;
	tank["wide"] = 16;
	tank["turn"] = 160;
	tank["slope"] = 43;
	tank["depth"] = 0;
	tank["sight"] = 420;
	tank["weapons"] = Array::make("bolt");
	gun["name"] = "bolt";
	gun["kind"] = "cannon";
	gun["damage"] = 62;
	gun["reload"] = 1.1;
	gun["speed"] = 560;
	gun["blast"] = 12;
	gun["range"] = 195;
	base["name"] = "hq";
	base["wide"] = 48;
	base["health"] = 1850;
	base["height"] = 42;
	config["units"] = Array::make(tank, base);
	config["weapons"] = Array::make(gun);
	config["size"] = Vector2(2048, 2048);
	config["heights"] = scaled;
	battle.instantiate();
	if (!battle->start(config) || !battle->add_team(0, 0, 0, 0) || !battle->add_team(1, 1, 0, 0)) {
		battle.unref();
		return false;
	}
	world = map;
	root = memnew(Node3D);
	root->set_name("Skirmish");
	world->add_child(root);
	for (size_t i = 0; i < n; i++)
		route.emplace_back(xy[2 * i], xy[2 * i + 1]);
	for (int team : {0, 1}) {
		const auto start = team ? route.back() : route.front();
		hq[team] = spawn(team, true, start);
		stock[team] = 30;
		if (hq[team] < 0) {
			end();
			return false;
		}
		for (int i = 0; i < 4; i++) {
			Vector2 offset((i % 2 ? 5.f : -5.f), (i / 2 ? 5.f : -5.f));
			if (spawn(team, false, start + offset) < 0) {
				end();
				return false;
			}
		}
	}
	for (int i = 0; i < 3; ++i) {
		auto &d = depots[i];
		d.at = route[(i + 1) * (n - 1) / 4];
		auto *pole = memnew(Node3D);
		root->add_child(pole);
		pole->set_position({d.at.x, float(world->height(d.at)), d.at.y});
		disc(pole, 2.4, Color(0.24, 0.2, 0.11));
		block(pole, {0, 1.7, 0}, {0.42, 3.6, 0.42}, Color(0.1, 0.12, 0.17));
		d.beacon = block(pole, {0, 4, 0}, {2.6, 2.6, 2.6}, team_colour(-1), false);
		d.beacon->set_rotation({0.78, 0.4, 0.78});
	}
	all();
	draw();
	return true;
}

void CommandWorldMatch::end() {
	if (root) {
		world->remove_child(root);
		root->queue_free();
	}
	*this = CommandWorldMatch();
}

bool CommandWorldMatch::buy(int team) {
	if (winner != -1 || stock[team] < 30 || units[team] >= 20)
		return false;
	const auto base = team ? route.back() : route.front();
	for (Vector2 offset :
		 {Vector2(5, 0), Vector2(-5, 0), Vector2(0, 5), Vector2(0, -5), Vector2(5, 5), Vector2(-5, -5), Vector2(5, -5), Vector2(-5, 5)}) {
		const auto p = base + offset;
		if (std::any_of(pieces.begin(), pieces.end(), [&](const auto &q) { return q.second.at.distance_to(p) < 3.1; }))
			continue;
		if (spawn(team, false, p) < 0)
			return false;
		stock[team] -= 30;
		draw();
		return true;
	}
	return false;
}

void CommandWorldMatch::all() {
	squad.clear();
	for (auto &[id, p] : pieces)
		if (!p.team && !p.base)
			squad.push_back(id);
}
void CommandWorldMatch::select(Vector2 at) {
	float best = 5;
	squad.clear();
	for (auto &[id, p] : pieces) {
		const float d = p.at.distance_to(at);
		if (p.team == 0 && !p.base && d < best) {
			best = d;
			squad.clear();
			squad.push_back(id);
		}
	}
}
bool CommandWorldMatch::order(Vector2 at) {
	if (winner != -1 || squad.is_empty())
		return false;
	for (auto &[id, p] : pieces)
		if (p.team && p.at.distance_to(at) < (p.base ? 6 : 3))
			return battle->attack(squad, id, false);
	return battle->fight(squad, simulation(at), false);
}

void CommandWorldMatch::tick() {
	battle->step(1);
	const int f = battle->get_frame();
	for (auto it = pieces.begin(); it != pieces.end();) {
		auto &[id, p] = *it;
		const auto state = battle->get_unit(id, -1);
		if (state.is_empty()) {
			if (!p.base)
				--units[p.team];
			const int index = squad.find(id);
			if (index >= 0)
				squad.remove_at(index);
			p.node->queue_free();
			it = pieces.erase(it);
			continue;
		}
		p.at = editor(state["at"]);
		++it;
	}
	if (!pieces.count(hq[0]) || !pieces.count(hq[1])) {
		winner = pieces.count(hq[0]) ? 0 : pieces.count(hq[1]) ? 1 : 2;
		return;
	}
	if (f > 0 && f % 30 == 0) {
		++stock[0];
		++stock[1];
		for (auto &depot : depots) {
			int present = 0;
			for (auto &[id, p] : pieces)
				if (!p.base && depot.at.distance_to(p.at) <= 10)
					present |= 1 << p.team;
			if ((present == 1 || present == 2) && depot.owner != present - 1) {
				depot.owner = present - 1;
				tint(depot.beacon, team_colour(depot.owner));
			}
			if (depot.owner >= 0 && present != 3)
				stock[depot.owner] += 2;
		}
		if (f % 180 == 0)
			buy(1);
	}
	// Send the red force down the validated route, then attack the base.
	if (f == 1 || (f > 0 && f % 120 == 0)) {
		for (auto &[id, p] : pieces) {
			if (!p.team || p.base)
				continue;
			PackedInt32Array one;
			one.push_back(id);
			if (p.at.distance_to(route.front()) < 30) {
				battle->attack(one, hq[0], false);
			} else {
				size_t nearest = 0;
				for (size_t i = 1; i < route.size(); ++i)
					if (route[i].distance_squared_to(p.at) < route[nearest].distance_squared_to(p.at))
						nearest = i;
				battle->fight(one, simulation(route[nearest > 8 ? nearest - 8 : 0]), false);
			}
		}
	}
}

void CommandWorldMatch::draw() {
	for (auto &[id, p] : pieces) {
		const auto state = battle->get_unit(id, -1);
		if (state.is_empty())
			continue;
		p.node->set_position({p.at.x, float(world->height(p.at)), p.at.y});
		p.node->set_rotation({0, float(Math::deg_to_rad(double(state["degrees"]))), 0});
		p.bar->set_global_rotation(Vector3());
		p.bar->set_scale({std::max(.02f, float(state["health"])), 1, 1});
		if (p.base)
			continue;
		p.turret->set_global_rotation({0, float(Math::deg_to_rad(double(state["aim"]))), 0});
		p.ring->set_visible(squad.has(id));
		p.flash->set_visible(bool(state["firing"]));
	}
}

void CommandWorldMatch::advance(double seconds) {
	clock += std::min(0.25, seconds) * 30;
	while (clock >= 1 && winner == -1) {
		tick();
		clock -= 1;
	}
	draw();
}
Vector2 CommandWorldMatch::centre() const {
	return (route.front() + route.back()) / 2;
}
double CommandWorldMatch::distance() const {
	const auto a = centre();
	double extent = 70;
	for (const auto &p : route)
		extent = std::max({extent, std::abs(p.x - a.x) * 1.9, std::abs(p.y - a.y) * 3.4});
	return extent + 44;
}
String CommandWorldMatch::outcome() const {
	return winner < 0 ? "Blue vs Red" : winner == 0 ? "Victory" : winner == 1 ? "Defeat" : "Draw";
}
String CommandWorldMatch::score() const {
	return vformat("  Blue   %d tanks    %d supplies       /       Red   %d tanks    %d supplies  ", units[0], stock[0], units[1], stock[1]);
}
String CommandWorldMatch::hint() const {
	int owned = 0;
	for (const auto &d : depots)
		owned += d.owner == 0;
	return vformat("  %d selected    /    %d of 3 depots    /    %d s", squad.size(), owned, battle->get_frame() / 30);
}
Dictionary CommandWorldMatch::report() const {
	Dictionary info;
	info["active"] = active();
	if (!active())
		return info;
	info["frame"] = battle->get_frame();
	info["hash"] = battle->get_hash();
	info["winner"] = winner;
	info["selected"] = squad.size();
	info["blue"] = units[0];
	info["red"] = units[1];
	info["supplies"] = stock[0];
	info["home"] = route.front();
	info["enemy"] = route.back();
	info["length"] = int(route.size() - 1) * 4;
	Array sites, owners, tanks;
	for (const auto &d : depots) {
		sites.append(d.at);
		owners.append(d.owner);
	}
	for (const auto &[id, p] : pieces)
		if (!p.team && !p.base)
			tanks.append(p.at);
	info["depots"] = sites;
	info["owners"] = owners;
	info["tanks"] = tanks;
	return info;
}
