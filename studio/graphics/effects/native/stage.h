// Everything the effects keep and draw in one 3D world. The classes games use (classes.cpp) are thin covers of this.
#pragma once
#include "base.h"
#include "crew.h"

#include <cstdint>
#include <string>
#include <unordered_map>

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/node.hpp>

namespace fx {

// ---- effects described by text (recipes.cpp) ----
enum class Make : uint8_t { FLASH, FIRE, SMOKE, DUST, SPARKS, EMBERS, SHOCK, DEBRIS, LIGHT, SCAR, HAZE, COUNT };
struct Part {
	Make make = Make::FLASH;
	Range count{ 1, 1 }, life{ 1, 1 }, size{ 1, 1 }, speed, spin;
	float delay = 0, rate = 0, during = 0; // rate: so many a second, for `during` seconds (0: until stopped)
	float grow = 1, spread = 180, radius = 0, gravity = 0, drag = 0, stretch = 0, up = 0;
	float bright = 1, heat = 0, wear = 1, opacity = 1, range = 10, strength = 1;
	bool flat = false;
	Color color{ 1, 1, 1 }, smoke{ 0.2f, 0.2f, 0.2f };
};
struct Recipe {
	std::string name;
	std::vector<Part> parts;
};
// reads recipes; says what is wrong, a line for each fault ("" when nothing is)
std::string read_recipes(const std::string &text, std::vector<Recipe> &into);
extern const char *const BUILT_IN_RECIPES;
bool read_number(const std::string &s, float &v);
bool read_range(const std::string &s, Range &r);
bool read_color(const std::string &s, Color &c);

// ---- weather described by text (weather.cpp) ----
struct Weather {
	float rain = 0, snow = 0, rain_speed = 11, snow_speed = 1.6f, wind = 0, way = 0, gust = 0, wet = 0, puddles = 0, lying = 0, bright = 3;
	Range every{ 0, 0 }, range{ 30, 160 };
	Color rain_color{ 0.48f, 0.55f, 0.63f }, snow_color{ 0.87f, 0.91f, 1 }, bolt{ 0.48f, 0.6f, 1 };
	bool nothing() const { return rain <= 0 && snow <= 0 && wind <= 0 && wet <= 0 && lying <= 0 && every.b <= 0; }
};

// ---- what there is ----
// whose something is: each can be shown or not
enum By : uint8_t { BLASTS, SHOTS, TRAILS, SHIELDS, SCARS, FLAMES, HAZE, LIGHTS, ORBS, WEATHER };

struct Particle {
	Vector3 at, velocity, plane;
	int look; // its colours: see Looks
	Vector3 blown; // how far the wind had gone when it began
	double born;
	float life, from, to, turn, spin, gravity, drag, seed, wear, stretch;
	uint8_t shape;
	By by;
};
struct Chunk { // a flying bit
	Vector3 at, velocity, axis, shape;
	Color color, glow;
	double born;
	float life, floor, spin, gravity;
	By by;
};
struct Burst { // an effect that is happening
	int recipe;
	Vector3 at, way;
	float scale, strength;
	Color tint;
	uint64_t seed;
	double born;
	bool stopped;
	By by;
	float next[16];
	int look[16];
};
struct Lamp {
	Vector3 at;
	Color color;
	float range, energy, flicker, life, fade;
	double born, let_go; // let_go < 0: not yet
	uint64_t seed;
	By by;
	int bulb = -1; // the real light it may have
};
struct TrailPoint {
	Vector3 at, blown;
	double born;
	float far;
};
struct Trail {
	std::vector<TrailPoint> points;
	Color color;
	float width, life, seed;
	int style;
	By by;
	bool done;
};
struct Shot {
	int kind;
	Vector3 at, velocity, to;
	Color color;
	float size, life, seed;
	double born, end; // end < 0: not ending
	bool driven;
	By by;
	double moved; // when the game last moved it
	int64_t trail, lamp;
	float shed;
	int look;
	std::vector<float> path; // lightning: its pieces as they are drawn, kept until it jumps
	uint64_t path_of = 0;
	float flick = 1;
};
struct Shield {
	Vector3 at;
	float radius, strength, seed, open;
	Color color, weak;
	bool closing;
	struct {
		Vector3 way;
		float power;
		double born;
	} hits[4];
};
struct Orb {
	Vector3 at;
	float radius, energy, seed;
	Color color, second;
	double born;
};
struct Flame {
	Vector3 at, way;
	float radius, length, power, seed;
	int style;
	Color color, outer;
};
struct Haze {
	Vector3 at, way;
	float size, strength, seed, life; // life 0: until removed
	int style;
	By by;
	double born;
};
enum ShotKind { BOLT, PLASMA, BIG, MISSILE, BEAM, LIGHTNING, SKY };
enum TrailStyle { SMOKE_TRAIL, GLOW_TRAIL, ARC };

struct Stage {
	float unit = 1; // how many of the world's units a metre is. All in here is in metres; what comes in and goes out is not.
	bool all_on = true;
	uint32_t off = 0; // a bit for each By
	By maker = BLASTS; // whose the things made now are
	bool shows(By b) const { return all_on && !(off & 1u << b); }
	void set_unit(float u);
	void set_shown(int by, bool on); // by < 0: all
	float beam_thick = 1, beam_bright = 1, beam_widest = 0.15f, beam_brightest = 2.2f;
	void set_beams(float thick, float bright, float widest, float brightest);

	RenderingServer *rs;
	RID scenario;
	int users = 0;
	double now = 0;
	// A standalone scene can process frame zero. Only skip a frame already
	// advanced by another effects node sharing this stage.
	uint64_t frame = UINT64_MAX, seed = 1, drawn_of = 0;
	Vector3 wind, steady_wind, blown; // blowing now; what the game set; how far it has gone
	Vector3 sun_way{ 0.4f, 0.8f, 0.3f };
	Color sun{ 1, 0.96f, 0.9f }, sky{ 0.35f, 0.4f, 0.5f };
	bool sun_changed = true;
	Eye eye;
	float cpu_ms = 0;

	std::vector<Recipe> recipes;
	std::unordered_map<std::string, int> recipe_of;
	Pile<Particle> particles;
	Pile<Chunk> chunks;
	Slots<Burst> bursts;
	Slots<Lamp> lamps;
	Slots<Trail> trails;
	Slots<Shot> shots;
	Slots<Shield> shields;
	Slots<Orb> orbs;
	Slots<Flame> flames;
	Slots<Haze> hazes;

	Stage(RID p_scenario);
	~Stage();
	static Stage *enter(RID scenario);
	static void leave(Stage *s);
	void update(Node *from, double dt);
	void clear();
	uint64_t next_seed() { return scramble(seed * 0x9e3779b97f4a7c15ull + ++drawn_of); }

	std::string add_recipes(const std::string &text);
	int64_t play(const std::string &name, const Vector3 &at, const Vector3 &way, float scale, const Color &tint, uint64_t p_seed);
	int64_t add_lamp(const Vector3 &at, const Color &c, float range, float energy, float flicker, float life);
	void add_scar(const Vector3 &at, const Vector3 &normal, float size, float life, const Color &soot, const Color &glow, float cooling);
	int64_t add_trail(const Color &c, float width, float life, int style);
	void extend(int64_t trail, const Vector3 &at);
	int64_t add_haze(const Vector3 &at, const Vector3 &way, float size, float strength, int style, float life);
	int64_t add_shot(int kind, const Vector3 &at, const Vector3 &velocity, const Vector3 &to, const Color &c, float size, float life);
	void end_shot(int64_t id);

	int max_lamps = 64, max_scars = 4096;
	float fall_share = 1; // of the rain's and snow's quads that are drawn (a weak GPU: less)
	int lamps_lit = 0;
	std::unordered_map<std::string, Weather> weathers;
	Weather weather, was, become;
	bool weather_on = false, wind_told = false;
	float flash = 0, floor_height = 0;
	std::vector<Vector3> struck; // where lightning struck, for whoever tells the game
	std::string add_weathers(const std::string &text);
	bool turn_weather(const std::string &name, float seconds);
	void strike_sky(const Vector3 &at, float bright, const Color &c);
	void end_weather();

	void set_scar_picture(RID texture);
	void set_max_scars(int n);
	void prepare();
	RID material_of(const char *layer);
	Dictionary counts() const;

private:
	Layer sprites, lines, balls, jets, ribbons, bubbles, marks, bent, bits;
	RID noise, puffs, scar_picture;
	struct Bulb {
		RID light, instance;
		int64_t lamp = 0;
		Color color;
		bool on = false;
	};
	std::vector<Bulb> bulbs;
	std::vector<uint8_t> scar_by, scar_by_other;
	std::vector<float> scar_data, scar_other; // a ring of marks, 20 floats each
	int scar_count = 0, scar_next = 0;
	bool scars_changed = false;
	double scars_until = 0;

	// The colours sprites have: hot, opacity, cold, heat. There are few, so a picture holds them and each sprite has only a number.
	struct Looks {
		static constexpr int WIDE = 128, MOST = WIDE / 2 * 64;
		std::vector<float> texels; // two texels each
		std::unordered_map<std::string, int> known;
		RID texture;
		bool changed = false;
	} looks;
	int look_of(const Color &hot, const Color &cold);
	void sort_looks();

	// things to be drawn far to near
	struct Sorted {
		int wide = 20;
		static constexpr uint32_t HOLE = 0xffffffff; // a place kept for something that turned out not to be drawn
		Pile<float> data;
		Pile<uint32_t> keys;
		Pile<uint64_t> order, other;
		float reach = 0; // how far the farthest-reaching one goes from its place
		static uint32_t key(float far) { return 0xffff - uint32_t(std::clamp(std::log2(std::max(far, 0.05f) + 1) * 4096.0f, 0.0f, 65535.0f)); }
		float *add(float far) {
			*keys.grow(1) = key(far);
			return data.grow(wide);
		}
		size_t keep(size_t n) { // n places, to be filled or made holes
			data.grow(n * wide);
			keys.grow(n);
			return keys.n - n;
		}
		size_t sort(); // how many there are; `order` has their numbers in its low halves
		void clear() {
			data.clear();
			keys.clear();
			reach = 0;
		}
	} soft, cords;
	// pieces of effects to be made, all at once
	struct Fill {
		const Part *part;
		Vector3 at, way;
		Color tint;
		float scale;
		double born;
		Chance chance;
		int count, look;
		By by;
		size_t base;
	};
	std::vector<Fill> fills;
	struct Strike {
		size_t shot;
		float left;
		size_t first; // where its pieces begin
	};
	size_t strike_pieces = 0;
	std::vector<Strike> strikes;
	std::vector<std::pair<size_t, size_t>> ribbons_to_do; // a trail, and its first place
	Pile<float> scratch;
	Pile<uint8_t> seen;

	static constexpr int FALL = 32000;
	Ref<Shader> fall_shader, ground_shader;
	RID fall_instance, fall_many, fall_mesh, fall_material, ground_instance, ground_mesh, ground_material, flash_instance, flash_light;
	bool fall_on = false, ground_on = false, flash_on = false;
	float turning = 0, turned = 0, flash_power = 0;
	double next_bolt = 0, flash_born = 0;
	Color flash_color;
	Chance weather_chance{ 0 };
	Vector3 rain_moved, snow_moved;
	void step_weather(double dt);
	void make_fall();
	void make_ground();

	Layer &need(Layer &l, const char *name);
	RID picture(RID &r, std::vector<uint8_t> (*make)(int), int size);
	void look(Node *from);
	void spawn(Burst &b, size_t part, double born, int count, Chance &c);
	void fill(Fill &f);
	void step_bursts();
	void step_shots(double dt);
	void draw_particles();
	void draw_chunks();
	void draw_sprite(const Vector3 &at, float size, const Vector3 &way, float turn, int shape, float age, float seed, float wear, int look);
	void draw_line(const Vector3 &a, const Vector3 &b, float w, int style, float seed, float age, float left, const Color &c);
	bool sprite_at(float *o, uint32_t &key, float &reach, const Vector3 &at, float size, const Vector3 &way, float turn, int shape, float age, float seed, float wear, int look) const;
	void cord_at(float *o, uint32_t &key, float &reach, const Vector3 &a, const Vector3 &b, float wa, float wb, float da, float db, float aa, float ab, float fa, float fb, int style, float seed, const Color &c) const;
	void cord_key(const float *o, uint32_t &key, float &reach) const;
	void draw_arcs();
	void arc_path(Shot &s) const;
	void arc_at(Shot &s, float left, size_t place, float &reach);
	void draw_trails();
	void draw_lamps();
	void send(Sorted &s, Layer &l, const char *name);
};

extern const char *shader_text(const char *name); // from the files in shaders/, put in by embed.py

} // namespace fx
