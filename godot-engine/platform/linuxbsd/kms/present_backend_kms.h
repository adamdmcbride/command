/**************************************************************************/
/*  present_backend_kms.h                                                                  */
/**************************************************************************/
/* KMS kiosk backend of the layered presentation system (MIT, like the    */
/* rest of the engine).                                                   */
/**************************************************************************/

#pragma once

#include "servers/rendering/present_layers.h"

// Kiosk backend: no compositor. Owns a DRM/KMS device (it needs DRM master), allocates scanout
// buffers on the display device, imports them into Vulkan (dma-buf, linear) and gives every layer
// one KMS plane: the display controller scales and blends the planes while scanning out.
//
// Why not VK_KHR_display swapchains: Mesa's display WSI (V3DV, Pi 5) exposes planes with opaque alpha
// only and a source extent fixed to the mode size, so it can neither scale nor blend. VK_EXT_acquire_drm_display
// has the same limit (it hands over the display, not the planes). Plane scaling and blending
// therefore go through atomic KMS commits, with the buffers rendered by the same Vulkan device.
class PresentBackendKMS : public PresentBackend {
public:
	struct Settings {
		String device; // "" = first card with a connected connector.
		Size2i mode_size; // Requested output mode; (0,0) = preferred.
		int buffers = 4;
		int dump_every = 0; // With dump_dir: also rewrite the dump every N presented frames (for pictures of a run in progress).
		String dump_dir; // Writes the last picture of every layer at shutdown (raw RGBA, for comparing).
	};

	struct Impl;

private:
	Impl *impl = nullptr;

public:
	static PresentBackendKMS *create(const Settings &p_settings, String &r_error);
	virtual String get_name() const override { return "kms"; }
	virtual Size2i get_output_size() const override;
	virtual int layer_create(const LayerConfig &p_config) override;
	virtual void layer_free(int p_layer) override;
	virtual bool layer_set_source_size(int p_layer, const Size2i &p_size) override;
	virtual void layer_set_dest_rect(int p_layer, const Rect2i &p_rect) override;
	virtual RID layer_acquire(int p_layer) override;
	virtual void present() override;
	virtual void shutdown() override;
	PresentBackendKMS() {}
	~PresentBackendKMS();
};
