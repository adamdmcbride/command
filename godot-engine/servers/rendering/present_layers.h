/**************************************************************************/
/*  present_layers.h                                                      */
/**************************************************************************/
/* Layered presentation: the picture is handed to the display as several  */
/* layers (e.g. a scene layer at a lower internal size and a UI layer at  */
/* native size) that the display hardware or the platform compositor      */
/* scales and blends. Licensed like the rest of the engine (MIT).         */
/**************************************************************************/

#pragma once

#include "core/math/rect2i.h"
#include "core/math/vector2i.h"
#include "core/string/ustring.h"
#include "core/templates/rid.h"

// A backend knows how to put N layers on a display. The engine only ever talks to PresentLayers.
// Layer buffers are rendering-device textures owned by the backend (imported from whatever the
// platform scans out from); the renderer copies a finished picture into the buffer returned by
// layer_acquire(), and present() hands the finished buffers of all layers to the platform at once.
class PresentBackend {
public:
	struct LayerConfig {
		String name;
		int z_order = 0; // 0 = bottom.
		bool alpha = false; // Premultiplied alpha blended over the layers below.
		Size2i source_size; // Size of the picture the engine draws.
		Rect2i dest_rect; // Where it appears on the output; the platform scales source to this.
	};

	virtual ~PresentBackend() {}
	virtual String get_name() const = 0;
	virtual Size2i get_output_size() const = 0;
	virtual int layer_create(const LayerConfig &p_config) = 0; // Returns a layer id >= 0, or -1.
	virtual void layer_free(int p_layer) = 0;
	virtual bool layer_set_source_size(int p_layer, const Size2i &p_size) = 0;
	virtual void layer_set_dest_rect(int p_layer, const Rect2i &p_rect) = 0;
	virtual RID layer_acquire(int p_layer) = 0; // Texture to draw the next picture of the layer into.
	virtual void present() = 0; // After the frame that filled the acquired buffers was submitted.
	virtual void shutdown() {}
};

class PresentLayers {
public:
	enum Layer {
		LAYER_SCENE,
		LAYER_UI,
		LAYER_MAX
	};

private:
	static PresentLayers *singleton;
	PresentBackend *backend = nullptr;
	int ids[LAYER_MAX] = { -1, -1 };
	Size2i source_sizes[LAYER_MAX];
	bool dirty_frame = false;

public:
	static PresentLayers *get_singleton() { return singleton; }
	static bool is_active() { return singleton && singleton->backend; }

	// Settings come in from outside (project settings / command line / environment), never from the game:
	//   rendering/present_layers/mode          "off" | "auto"
	//   rendering/present_layers/scene_filter  reserved: how the display scales the scene layer
	void set_backend(PresentBackend *p_backend); // Takes ownership.
	PresentBackend *get_backend() const { return backend; }
	Size2i get_output_size() const { return backend ? backend->get_output_size() : Size2i(); }

	// Creates (or resizes) the layer. dest_rect empty = whole output.
	bool setup_layer(Layer p_layer, const Size2i &p_source_size, const Rect2i &p_dest_rect, bool p_alpha);
	bool has_layer(Layer p_layer) const { return backend && ids[p_layer] >= 0; }
	Size2i get_source_size(Layer p_layer) const { return source_sizes[p_layer]; }

	// Copies a rendering-device texture (same size and format as the layer) into the layer's next buffer.
	bool submit(Layer p_layer, RID p_rd_texture);
	// Called by the renderer after the frame was submitted.
	void present();

	PresentLayers();
	~PresentLayers();
};
