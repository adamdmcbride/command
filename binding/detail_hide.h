// What hides behind other things is not drawn: each frame's depth, drawn first with what could be seen a frame ago, shows which of a
// CommandDetail's clusters can be seen now. The way of Bevy and NVIDIA's vk_lod_clusters: two looks, so that nothing is ever missing.
#pragma once
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/compositor_effect.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/render_data.hpp>
#include <godot_cpp/classes/texture2drd.hpp>

#include <memory>
#include <mutex>
#include <vector>

namespace command {
// One part of one CommandDetail, on the graphics processor.
struct Hidden {
	std::shared_ptr<std::vector<float>> balls; // round each cluster: middle and radius
	godot::Ref<godot::MultiMesh> copies; // what is drawn
	godot::Ref<godot::Texture2DRD> shown;
	// asked for by the game, taken by the drawing
	std::vector<uint32_t> cut;
	godot::Transform3D at;
	bool fresh = false, off = false;
	uint64_t by = 0; // whose it is
	// the drawing's own
	godot::RID cut_buffer, hidden_buffer, ball_buffer, list, set;
	size_t room = 0, many = 0;

	~Hidden();
	void draw(const std::vector<float> &ids, const std::vector<float> &places, const godot::Transform3D &where);
	static std::mutex mutex;
};
bool can_hide();
} // namespace command

class CommandDetailHider : public godot::CompositorEffect {
	GDCLASS(CommandDetailHider, godot::CompositorEffect);

	std::vector<std::weak_ptr<command::Hidden>> all;
	godot::RID shader, pipeline, narrow_shader, narrow, many_shader, many, sampler, far, far_set;
	std::vector<godot::RID> levels, narrow_sets;
	godot::Vector2i size;
	godot::RID depth;
	int samples = 1; // of each dot of the depth
	uint64_t frame = 1;
	bool bad = false;

	bool ready();
	void fit(const godot::Vector2i &to);
	void dispatch(command::Hidden &part, bool second, const godot::Transform3D &view, const godot::Projection &lens);
	std::vector<std::shared_ptr<command::Hidden>> live();
	void first();
	void begin();

protected:
	static void _bind_methods();

public:
	CommandDetailHider();
	~CommandDetailHider();
	void add(const std::shared_ptr<command::Hidden> &part);
	void _render_callback(int32_t type, godot::RenderData *data) override;
	// The one of a camera's view.
	static godot::Ref<CommandDetailHider> of(godot::Camera3D *camera);
};
