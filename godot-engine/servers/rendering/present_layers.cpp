/**************************************************************************/
/*  present_layers.h                                                      */
/**************************************************************************/
/* Layered presentation: the picture is handed to the display as several  */
/* layers (e.g. a scene layer at a lower internal size and a UI layer at  */
/* native size) that the display hardware or the platform compositor      */
/* scales and blends. Licensed like the rest of the engine (MIT).         */
/**************************************************************************/

#include "present_layers.h"

#include "servers/rendering/rendering_device.h"

PresentLayers *PresentLayers::singleton = nullptr;

void PresentLayers::set_backend(PresentBackend *p_backend) {
	if (backend) {
		backend->shutdown(); // Writes what it was asked to, releases its buffers.
		for (int i = 0; i < LAYER_MAX; i++) {
			ids[i] = -1;
		}
		memdelete(backend);
	}
	backend = p_backend;
}

bool PresentLayers::setup_layer(Layer p_layer, const Size2i &p_source_size, const Rect2i &p_dest_rect, bool p_alpha) {
	ERR_FAIL_NULL_V(backend, false);
	Rect2i dest = p_dest_rect.size == Size2i() ? Rect2i(Point2i(), backend->get_output_size()) : p_dest_rect;
	if (ids[p_layer] < 0) {
		PresentBackend::LayerConfig config;
		config.name = p_layer == LAYER_SCENE ? "scene" : "ui";
		config.z_order = p_layer;
		config.alpha = p_alpha;
		config.source_size = p_source_size;
		config.dest_rect = dest;
		ids[p_layer] = backend->layer_create(config);
		ERR_FAIL_COND_V(ids[p_layer] < 0, false);
	} else {
		if (source_sizes[p_layer] != p_source_size) {
			ERR_FAIL_COND_V(!backend->layer_set_source_size(ids[p_layer], p_source_size), false);
		}
		backend->layer_set_dest_rect(ids[p_layer], dest);
	}
	source_sizes[p_layer] = p_source_size;
	return true;
}

bool PresentLayers::submit(Layer p_layer, RID p_rd_texture) {
	if (!backend || ids[p_layer] < 0) {
		return false;
	}
	RID dst = backend->layer_acquire(ids[p_layer]);
	if (dst.is_null()) {
		return false;
	}
	RenderingDevice *rd = RenderingDevice::get_singleton();
	Size2i size = source_sizes[p_layer];
	Error err = rd->texture_copy(p_rd_texture, dst, Vector3(), Vector3(), Vector3(size.x, size.y, 1), 0, 0, 0, 0);
	ERR_FAIL_COND_V_MSG(err != OK, false, "Present layer copy failed (size or format differs from the layer).");
	dirty_frame = true;
	return true;
}

void PresentLayers::present() {
	if (backend && dirty_frame) {
		backend->present();
		dirty_frame = false;
	}
}

PresentLayers::PresentLayers() {
	singleton = this;
}

PresentLayers::~PresentLayers() {
	set_backend(nullptr);
	singleton = nullptr;
}
