// The Godot class CommandUpscale (native_upscaler_v1.gd): one vendor's upscaler on the
// engine's device. All on the rendering thread. Texts: "" is nothing wrong.
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/godot.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/vector2.hpp>
#include <godot_cpp/variant/vector2i.hpp>

#include "../src/upscale.h"

namespace godot {

class CommandUpscale : public RefCounted {
	GDCLASS(CommandUpscale, RefCounted)

public:
	~CommandUpscale() override { close(); }

	String why_not(const String& kind, const String& folder, const String& driver) const {
		const std::string name(kind.utf8().get_data());
		if (upscale::make_vendor(name) == nullptr) {
			return "this copy of the game was built without it";
		}
		upscale::Library library;
		return library.open(upscale::join(folder.utf8().get_data(), upscale::file_of(name, driver.utf8().get_data()))) ? "" : "its file cannot be loaded";
	}

	String version(const String& kind, const String& folder) const { return vendor_ != nullptr ? String(vendor_->version().c_str()) : String(); }

	String open(const String& kind, const String& folder, const Dictionary& of) {
		close();
		upscale::Setup setup;
		const Vector2i render = of.get("render", Vector2i());
		const Vector2i size = of.get("size", Vector2i());
		setup.driver = String(of.get("driver", "")).utf8().get_data();
		setup.provider = String(of.get("provider", "")).utf8().get_data();
		setup.device = pointer(of, "device");
		setup.queue = pointer(of, "queue");
		setup.physical = pointer(of, "physical");
		setup.instance = pointer(of, "instance");
		setup.family = uint32_t(int64_t(of.get("family", 0)));
		setup.device_proc = setup.driver == "vulkan" ? upscale::vulkan_device_proc(setup.instance) : nullptr;
		setup.render_width = uint32_t(render.x);
		setup.render_height = uint32_t(render.y);
		setup.width = uint32_t(size.x);
		setup.height = uint32_t(size.y);
		setup.frames = uint32_t(int64_t(of.get("frames", 2)));
		setup.hdr = bool(of.get("hdr", true));
		backend_ = upscale::make_backend(setup.driver);
		vendor_ = upscale::make_vendor(kind.utf8().get_data());
		if (backend_ == nullptr || vendor_ == nullptr) {
			close();
			return "this copy of the game was built without it";
		}
		std::string wrong = backend_->open(setup);
		if (wrong.empty()) {
			wrong = vendor_->open(folder.utf8().get_data(), setup);
		}
		if (!wrong.empty()) {
			close();
		}
		return wrong.c_str();
	}

	String evaluate(const Dictionary& of) {
		if (vendor_ == nullptr) {
			return "it was not opened";
		}
		upscale::Frame f;
		const Vector2i render = of.get("render", Vector2i());
		const Vector2i size = of.get("size", Vector2i());
		const Vector2 jitter = of.get("jitter", Vector2());
		f.color = pointer(of, "color");
		f.depth = pointer(of, "depth");
		f.motion = pointer(of, "motion");
		f.reactive = pointer(of, "reactive");
		f.output = pointer(of, "output");
		if (f.color == nullptr || f.depth == nullptr || f.motion == nullptr || f.output == nullptr) {
			return "the engine gives no pictures";
		}
		f.render_width = uint32_t(render.x);
		f.render_height = uint32_t(render.y);
		f.width = uint32_t(size.x);
		f.height = uint32_t(size.y);
		f.jitter_x = float(jitter.x);
		f.jitter_y = float(jitter.y);
		f.reset = bool(of.get("reset", false));
		f.delta_ms = float(double(of.get("delta_ms", 16.6)));
		f.near_plane = float(double(of.get("near", 1.0)));
		f.far_plane = float(double(of.get("far", 1000.0)));
		f.fov = float(double(of.get("fov", 1.0)));
		f.sharpness = float(double(of.get("sharpness", 0.0)));
		void* list = nullptr;
		std::string wrong = backend_->begin(&list);
		if (wrong.empty()) {
			wrong = vendor_->record(list, f);
			// (what was begun is handed over in any case)
			const std::string after = backend_->submit();
			wrong = wrong.empty() ? after : wrong;
		}
		return wrong.c_str();
	}

	void close() {
		if (backend_ != nullptr) {
			backend_->wait();
		}
		vendor_.reset();
		backend_.reset();
	}

protected:
	static void _bind_methods() {
		ClassDB::bind_method(D_METHOD("why_not", "kind", "folder", "driver"), &CommandUpscale::why_not);
		ClassDB::bind_method(D_METHOD("version", "kind", "folder"), &CommandUpscale::version);
		ClassDB::bind_method(D_METHOD("open", "kind", "folder", "setup"), &CommandUpscale::open);
		ClassDB::bind_method(D_METHOD("evaluate", "frame"), &CommandUpscale::evaluate);
		ClassDB::bind_method(D_METHOD("close"), &CommandUpscale::close);
	}

private:
	static void* pointer(const Dictionary& of, const char* name) { return reinterpret_cast<void*>(uint64_t(int64_t(of.get(name, 0)))); }

	std::unique_ptr<upscale::Vendor> vendor_;
	std::unique_ptr<upscale::Backend> backend_;
};

static void start(ModuleInitializationLevel level) {
	if (level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		GDREGISTER_CLASS(CommandUpscale);
	}
}

static void stop(ModuleInitializationLevel) {}

}  // namespace godot

extern "C" GDExtensionBool GDE_EXPORT commandupscale_library_init(GDExtensionInterfaceGetProcAddress get, GDExtensionClassLibraryPtr library, GDExtensionInitialization* r) {
	godot::GDExtensionBinding::InitObject init(get, library, r);
	init.register_initializer(godot::start);
	init.register_terminator(godot::stop);
	init.set_minimum_library_initialization_level(godot::MODULE_INITIALIZATION_LEVEL_SCENE);
	return init.init();
}
