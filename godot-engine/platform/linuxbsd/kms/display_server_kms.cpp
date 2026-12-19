/**************************************************************************/
/*  display_server_kms.cpp                                                                  */
/**************************************************************************/
/* Kiosk display server: no window system, DRM/KMS planes (MIT).          */
/**************************************************************************/

#include "display_server_kms.h"

#include "core/config/project_settings.h"
#include "core/os/os.h"
#include "drivers/vulkan/rendering_context_driver_vulkan.h"
#include "platform/linuxbsd/kms/present_backend_kms.h"
#include "servers/rendering/present_layers.h"
#include "servers/rendering/renderer_rd/renderer_compositor_rd.h"
#include "servers/rendering/rendering_device.h"

// Vulkan context without a window system. The main window has a placeholder surface only so that the
// device is set up as the main (display) device; nothing is ever presented through it.
class RenderingContextDriverVulkanKMS : public RenderingContextDriverVulkan {
protected:
	virtual SurfaceID surface_create(const void *p_platform_data) override { return SurfaceID(memnew(Surface)); }

public:
	virtual bool device_supports_present(uint32_t p_device_index, SurfaceID p_surface) const override { return true; }
	virtual void surface_destroy(SurfaceID p_surface) override { memdelete((Surface *)p_surface); }
	Error add_main_window() { return window_create(DisplayServerEnums::MAIN_WINDOW_ID, nullptr); }
};

Vector<String> DisplayServerKMS::get_rendering_drivers_func() {
	Vector<String> drivers;
	drivers.push_back("vulkan");
	return drivers;
}

Vector<DisplayServerEnums::WindowID> DisplayServerKMS::get_window_list() const {
	Vector<DisplayServerEnums::WindowID> l;
	l.push_back(DisplayServerEnums::MAIN_WINDOW_ID);
	return l;
}

DisplayServer *DisplayServerKMS::create_func(const String &p_rendering_driver, DisplayServerEnums::WindowMode p_mode, DisplayServerEnums::VSyncMode p_vsync_mode, uint32_t p_flags, const Vector2i *p_position, const Vector2i &p_resolution, int p_screen, DisplayServerEnums::Context p_context, int64_t p_parent_window, Error &r_error) {
	DisplayServerKMS *ds = memnew(DisplayServerKMS(p_rendering_driver, p_resolution, r_error));
	if (r_error != OK) {
		memdelete(ds);
		return nullptr;
	}
	return ds;
}

void DisplayServerKMS::register_kms_driver() {
	register_create_function("kms", create_func, get_rendering_drivers_func);
}

DisplayServerKMS::DisplayServerKMS(const String &p_rendering_driver, const Vector2i &p_resolution, Error &r_error) {
	r_error = OK;
	RenderingContextDriverVulkanKMS *context = memnew(RenderingContextDriverVulkanKMS);
	rendering_context = context;
	if (context->initialize() != OK || context->add_main_window() != OK) {
		r_error = ERR_CANT_CREATE;
		return;
	}
	rendering_device = memnew(RenderingDevice);
	if (rendering_device->initialize(context, DisplayServerEnums::MAIN_WINDOW_ID) != OK) {
		r_error = ERR_UNAVAILABLE;
		return;
	}
	RendererCompositorRD::make_current();

	// Settings are passed in; the engine knows nothing about what the game draws.
	PresentBackendKMS::Settings settings;
	settings.device = OS::get_singleton()->get_environment("GODOT_PRESENT_KMS_DEVICE");
	settings.dump_dir = OS::get_singleton()->get_environment("GODOT_PRESENT_DUMP_DIR");
	settings.mode_size = p_resolution;
	settings.dump_every = OS::get_singleton()->get_environment("GODOT_PRESENT_DUMP_EVERY").to_int();
	if (OS::get_singleton()->has_environment("GODOT_PRESENT_KMS_BUFFERS")) {
		settings.buffers = CLAMP(OS::get_singleton()->get_environment("GODOT_PRESENT_KMS_BUFFERS").to_int(), 3, 6);
	}
	String error;
	PresentBackendKMS *backend = PresentBackendKMS::create(settings, error);
	if (!backend) {
		ERR_PRINT("Present layers (kms): " + error);
		r_error = ERR_CANT_CREATE;
		return;
	}
	layers = memnew(PresentLayers);
	layers->set_backend(backend);
	output_size = backend->get_output_size();
	size = output_size;
}

DisplayServerKMS::~DisplayServerKMS() {
	if (layers) {
		memdelete(layers); // Releases the scanout buffers while the device still exists.
	}
	if (rendering_device) {
		memdelete(rendering_device);
	}
	if (rendering_context) {
		memdelete(rendering_context);
	}
}
