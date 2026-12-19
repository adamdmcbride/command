/**************************************************************************/
/*  display_server_kms.h                                                                  */
/**************************************************************************/
/* Kiosk display server: no window system, DRM/KMS planes (MIT).          */
/**************************************************************************/

#pragma once

#include "servers/display/display_server_headless.h"

class RenderingContextDriver;
class RenderingDevice;
class PresentLayers;

// A display server without a window system: the output is the whole display, drawn as layers
// (PresentLayers) onto KMS planes. Input and audio are the platform's job and not handled here yet.
class DisplayServerKMS : public DisplayServerHeadless {
	GDSOFTCLASS(DisplayServerKMS, DisplayServerHeadless);

	RenderingContextDriver *rendering_context = nullptr;
	RenderingDevice *rendering_device = nullptr;
	PresentLayers *layers = nullptr;
	Size2i output_size;

	static Vector<String> get_rendering_drivers_func();
	static DisplayServer *create_func(const String &p_rendering_driver, DisplayServerEnums::WindowMode p_mode, DisplayServerEnums::VSyncMode p_vsync_mode, uint32_t p_flags, const Vector2i *p_position, const Vector2i &p_resolution, int p_screen, DisplayServerEnums::Context p_context, int64_t p_parent_window, Error &r_error);

public:
	static void register_kms_driver();

	virtual String get_name() const override { return "kms"; }
	virtual int get_screen_count() const override { return 1; }
	virtual Size2i screen_get_size(int p_screen = DisplayServerEnums::SCREEN_OF_MAIN_WINDOW) const override { return output_size; }
	virtual Rect2i screen_get_usable_rect(int p_screen = DisplayServerEnums::SCREEN_OF_MAIN_WINDOW) const override { return Rect2i(Point2i(), output_size); }
	virtual Vector<DisplayServerEnums::WindowID> get_window_list() const override;
	virtual DisplayServerEnums::WindowMode window_get_mode(DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) const override { return DisplayServerEnums::WINDOW_MODE_FULLSCREEN; }
	virtual bool window_can_draw(DisplayServerEnums::WindowID p_window = DisplayServerEnums::MAIN_WINDOW_ID) const override { return true; }
	virtual bool can_any_window_draw() const override { return true; }

	DisplayServerKMS(const String &p_rendering_driver, const Vector2i &p_resolution, Error &r_error);
	~DisplayServerKMS();
};
