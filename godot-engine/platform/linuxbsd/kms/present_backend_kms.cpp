/**************************************************************************/
/*  present_backend_kms.cpp                                                                  */
/**************************************************************************/
/* KMS kiosk backend of the layered presentation system (MIT, like the    */
/* rest of the engine).                                                   */
/**************************************************************************/

#include "present_backend_kms.h"

#include "core/config/engine.h"
#include "core/io/file_access.h"
#include "core/os/os.h"
#include "drivers/vulkan/godot_vulkan.h"
#include "servers/rendering/rendering_device.h"

#include "core/templates/pair.h"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

// libdrm headers (thirdparty/libdrm_headers) are used for types only; the library is loaded at run time.
#include "thirdparty/libdrm_headers/xf86drm.h"
#include "thirdparty/libdrm_headers/xf86drmMode.h"
#include "thirdparty/libdrm_headers/drm_fourcc.h"

#define DRM_FUNCS(X)                                                                                                         \
	X(drmModeGetResources) X(drmModeFreeResources) X(drmModeGetConnector) X(drmModeFreeConnector)                            \
	X(drmModeGetEncoder) X(drmModeFreeEncoder) X(drmModeGetPlaneResources) X(drmModeFreePlaneResources)                      \
	X(drmModeGetPlane) X(drmModeFreePlane) X(drmModeObjectGetProperties) X(drmModeFreeObjectProperties)                      \
	X(drmModeGetProperty) X(drmModeFreeProperty) X(drmModeAtomicAlloc) X(drmModeAtomicAddProperty)                           \
	X(drmModeAtomicCommit) X(drmModeAtomicFree) X(drmModeCreatePropertyBlob) X(drmModeAddFB2) X(drmModeRmFB)                 \
	X(drmSetClientCap) X(drmPrimeHandleToFD) X(drmIoctl) X(drmHandleEvent) X(drmModeDestroyPropertyBlob) X(drmDropMaster)

struct DrmLib {
	void *lib = nullptr;
#define X(n) decltype(&::n) n = nullptr;
	DRM_FUNCS(X)
#undef X
	bool load() {
		lib = dlopen("libdrm.so.2", RTLD_NOW);
		if (!lib) {
			return false;
		}
		bool ok = true;
#define X(n)                                         \
	n = (decltype(&::n))dlsym(lib, #n);              \
	ok = ok && n != nullptr;
		DRM_FUNCS(X)
#undef X
		return ok;
	}
};

struct PresentBackendKMS::Impl {
	struct Buffer {
		uint32_t handle = 0, pitch = 0, fb = 0;
		uint64_t size = 0;
		int prime_fd = -1;
		VkImage image = VK_NULL_HANDLE;
		VkDeviceMemory memory = VK_NULL_HANDLE;
		RID texture;
	};
	struct Layer {
		bool used = false;
		LayerConfig config;
		uint32_t plane = 0;
		Vector<Buffer> buffers;
		int next = 0, acquired = -1, held = -1, committed = -1, scanout = -1; // held: filled, not yet given to the display; committed: latest commit; scanout: the one before it (may still be on screen until the flip is done).
		bool geometry_dirty = true;
		bool fb_dirty = false;
		uint32_t fb_to_show = 0;
	};

	DrmLib drm;
	Settings settings;
	int fd = -1;
	uint32_t crtc_id = 0, connector_id = 0, mode_blob = 0;
	int crtc_index = 0;
	drmModeModeInfo mode = {};
	Layer layers[4];
	bool modeset_done = false, flip_pending = false;
	uint64_t frames = 0;
	VkDevice device = VK_NULL_HANDLE;
	VkPhysicalDevice phys = VK_NULL_HANDLE;
	HashMap<uint64_t, uint32_t> prop_cache; // (object id << 32 | name hash) -> property id.

	uint32_t prop(uint32_t p_obj, uint32_t p_type, const char *p_name) {
		uint64_t key = (uint64_t(p_obj) << 32) ^ String(p_name).hash();
		if (const uint32_t *c = prop_cache.getptr(key)) {
			return *c;
		}
		uint32_t found = 0;
		drmModeObjectProperties *props = drm.drmModeObjectGetProperties(fd, p_obj, p_type);
		if (props) {
			for (uint32_t i = 0; i < props->count_props && !found; i++) {
				drmModePropertyRes *pr = drm.drmModeGetProperty(fd, props->props[i]);
				if (pr) {
					if (strcmp(pr->name, p_name) == 0) {
						found = pr->prop_id;
					}
					drm.drmModeFreeProperty(pr);
				}
			}
			drm.drmModeFreeObjectProperties(props);
		}
		prop_cache[key] = found;
		return found;
	}
	uint64_t prop_value(uint32_t p_obj, uint32_t p_type, const char *p_name, uint64_t p_default) {
		uint64_t v = p_default;
		drmModeObjectProperties *props = drm.drmModeObjectGetProperties(fd, p_obj, p_type);
		if (props) {
			for (uint32_t i = 0; i < props->count_props; i++) {
				drmModePropertyRes *pr = drm.drmModeGetProperty(fd, props->props[i]);
				if (pr) {
					if (strcmp(pr->name, p_name) == 0) {
						v = props->prop_values[i];
					}
					drm.drmModeFreeProperty(pr);
				}
			}
			drm.drmModeFreeObjectProperties(props);
		}
		return v;
	}

	uint64_t enum_value(uint32_t p_obj, uint32_t p_type, const char *p_prop, const char *p_name, uint64_t p_default) {
		uint32_t id = prop(p_obj, p_type, p_prop);
		uint64_t v = p_default;
		if (id) {
			drmModePropertyRes *pr = drm.drmModeGetProperty(fd, id);
			if (pr) {
				for (int i = 0; i < pr->count_enums; i++) {
					if (strcmp(pr->enums[i].name, p_name) == 0) {
						v = pr->enums[i].value;
					}
				}
				drm.drmModeFreeProperty(pr);
			}
		}
		return v;
	}

	void print_plane_state(const Layer &l) {
		const uint32_t o = l.plane;
		print_line(vformat("KMS_PLANE_STATE layer=%s plane=%d crtc=%d fb=%d src=%dx%d dst=%dx%d at (%d,%d) alpha=%d blend=%d", l.config.name, (int)o,
				(int)prop_value(o, DRM_MODE_OBJECT_PLANE, "CRTC_ID", 0), (int)prop_value(o, DRM_MODE_OBJECT_PLANE, "FB_ID", 0),
				(int)(prop_value(o, DRM_MODE_OBJECT_PLANE, "SRC_W", 0) >> 16), (int)(prop_value(o, DRM_MODE_OBJECT_PLANE, "SRC_H", 0) >> 16),
				(int)prop_value(o, DRM_MODE_OBJECT_PLANE, "CRTC_W", 0), (int)prop_value(o, DRM_MODE_OBJECT_PLANE, "CRTC_H", 0),
				(int)prop_value(o, DRM_MODE_OBJECT_PLANE, "CRTC_X", 0), (int)prop_value(o, DRM_MODE_OBJECT_PLANE, "CRTC_Y", 0),
				(int)prop_value(o, DRM_MODE_OBJECT_PLANE, "alpha", 0), (int)prop_value(o, DRM_MODE_OBJECT_PLANE, "pixel blend mode", 99)));
	}

	void dump_layers(int64_t p_frame = -1) {
	if (settings.dump_dir.is_empty()) {
		return;
	}
	{
		for (int i = 0; i < 4; i++) {
			Impl::Layer &l = layers[i];
			int idx = l.held >= 0 ? l.held : l.committed;
			if (!l.used || idx < 0) {
				continue;
			}
			Impl::Buffer &b = l.buffers.write[idx];
			pollfd p = { b.prime_fd, POLLIN, 0 };
			poll(&p, 1, 3000); // Waits for the GPU's write to finish (implicit sync fence).
			drm_mode_map_dumb md = {};
			md.handle = b.handle;
			if (drm.drmIoctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &md) == 0) {
				void *map = mmap(nullptr, b.size, PROT_READ, MAP_SHARED, fd, md.offset);
				if (map != MAP_FAILED) {
					String path = vformat("%s/layer_%s_%dx%d_pitch%d%s.rgba", settings.dump_dir, l.config.name, l.config.source_size.x, l.config.source_size.y, (int)b.pitch, p_frame >= 0 ? vformat("_f%06d", (int)p_frame) : String());
					Ref<FileAccess> f = FileAccess::open(path, FileAccess::WRITE);
					if (f.is_valid()) {
						f->store_buffer((const uint8_t *)map, b.size);
					}
					munmap(map, b.size);
				}
			}
		}
	}
	}

	static void flip_handler(int, unsigned int, unsigned int, unsigned int, void *p_data) {
		((Impl *)p_data)->flip_pending = false;
	}

	void wait_flip() {
		while (flip_pending) {
			pollfd p = { fd, POLLIN, 0 };
			int r = poll(&p, 1, 500);
			if (r <= 0) {
				flip_pending = false; // Never hang the game on a lost event.
				break;
			}
			drmEventContext ctx = {};
			ctx.version = 2;
			ctx.page_flip_handler = flip_handler;
			// libdrm hands the user data given at commit to the handler.
			drm.drmHandleEvent(fd, &ctx);
		}
	}

	bool open_device(String &r_error) {
		Vector<String> candidates;
		if (!settings.device.is_empty()) {
			candidates.push_back(settings.device);
		} else {
			for (int i = 0; i < 8; i++) {
				candidates.push_back(vformat("/dev/dri/card%d", i));
			}
		}
		for (const String &path : candidates) {
			int f = open(path.utf8().get_data(), O_RDWR | O_CLOEXEC);
			if (f < 0) {
				continue;
			}
			drmModeRes *res = drm.drmModeGetResources(f);
			if (!res) {
				close(f);
				continue;
			}
			bool has_connected = false;
			for (int c = 0; c < res->count_connectors && !has_connected; c++) {
				drmModeConnector *conn = drm.drmModeGetConnector(f, res->connectors[c]);
				if (conn) {
					has_connected = conn->connection == DRM_MODE_CONNECTED && conn->count_modes > 0;
					drm.drmModeFreeConnector(conn);
				}
			}
			drm.drmModeFreeResources(res);
			if (has_connected) {
				fd = f;
				print_line("present layers (kms): using " + path);
				return true;
			}
			close(f);
		}
		r_error = "no DRM device with a connected display that this process can open (is another process the DRM master?)";
		return false;
	}

	bool pick_output(String &r_error) {
		drm.drmSetClientCap(fd, DRM_CLIENT_CAP_UNIVERSAL_PLANES, 1);
		if (drm.drmSetClientCap(fd, DRM_CLIENT_CAP_ATOMIC, 1) != 0) {
			r_error = "no atomic KMS";
			return false;
		}
		drmModeRes *res = drm.drmModeGetResources(fd);
		ERR_FAIL_NULL_V(res, false);
		drmModeConnector *conn = nullptr;
		for (int c = 0; c < res->count_connectors; c++) {
			drmModeConnector *cc = drm.drmModeGetConnector(fd, res->connectors[c]);
			if (cc && cc->connection == DRM_MODE_CONNECTED && cc->count_modes > 0) {
				conn = cc;
				break;
			}
			if (cc) {
				drm.drmModeFreeConnector(cc);
			}
		}
		if (!conn) {
			drm.drmModeFreeResources(res);
			r_error = "no connected connector";
			return false;
		}
		connector_id = conn->connector_id;
		int best = -1;
		for (int m = 0; m < conn->count_modes; m++) {
			const drmModeModeInfo &mi = conn->modes[m];
			bool match = settings.mode_size == Size2i() ? (mi.type & DRM_MODE_TYPE_PREFERRED) : (mi.hdisplay == settings.mode_size.x && mi.vdisplay == settings.mode_size.y);
			if (match && (best < 0 || mi.vrefresh > conn->modes[best].vrefresh)) {
				best = m;
			}
		}
		if (best < 0) {
			best = 0;
		}
		mode = conn->modes[best];
		// A CRTC: the one the connector's encoder uses now, else any the encoder can use.
		crtc_id = 0;
		for (int e = 0; e < conn->count_encoders && !crtc_id; e++) {
			drmModeEncoder *enc = drm.drmModeGetEncoder(fd, conn->encoders[e]);
			if (enc) {
				if (enc->crtc_id) {
					crtc_id = enc->crtc_id;
				} else {
					for (int c = 0; c < res->count_crtcs; c++) {
						if (enc->possible_crtcs & (1u << c)) {
							crtc_id = res->crtcs[c];
							break;
						}
					}
				}
				drm.drmModeFreeEncoder(enc);
			}
		}
		for (int c = 0; c < res->count_crtcs; c++) {
			if (res->crtcs[c] == crtc_id) {
				crtc_index = c;
			}
		}
		drm.drmModeFreeConnector(conn);
		drm.drmModeFreeResources(res);
		if (!crtc_id) {
			r_error = "no CRTC for the connector";
			return false;
		}
		drm.drmModeCreatePropertyBlob(fd, &mode, sizeof(mode), &mode_blob);
		print_line(vformat("present layers (kms): mode %dx%d@%d", mode.hdisplay, mode.vdisplay, mode.vrefresh));
		return true;
	}

	// Plane for a layer: layer 0 takes the primary plane, the others overlays, lowest id first.
	uint32_t pick_plane(int p_z, uint32_t p_fourcc) {
		drmModePlaneRes *pr = drm.drmModeGetPlaneResources(fd);
		ERR_FAIL_NULL_V(pr, 0);
		Vector<Pair<int, uint32_t>> found; // type (1 primary, 0 overlay), id
		for (uint32_t i = 0; i < pr->count_planes; i++) {
			drmModePlane *pl = drm.drmModeGetPlane(fd, pr->planes[i]);
			if (!pl) {
				continue;
			}
			bool fmt = false;
			for (uint32_t f = 0; f < pl->count_formats; f++) {
				fmt = fmt || pl->formats[f] == p_fourcc;
			}
			uint64_t type = prop_value(pl->plane_id, DRM_MODE_OBJECT_PLANE, "type", 99);
			if ((pl->possible_crtcs & (1u << crtc_index)) && fmt && (type == 0 || type == 1)) {
				bool taken = false;
				for (int l = 0; l < 4; l++) {
					taken = taken || (layers[l].used && layers[l].plane == pl->plane_id);
				}
				if (!taken) {
					found.push_back(Pair<int, uint32_t>(int(type), pl->plane_id));
				}
			}
			drm.drmModeFreePlane(pl);
		}
		drm.drmModeFreePlaneResources(pr);
		uint32_t result = 0;
		for (int pass = 0; pass < 2 && !result; pass++) {
			for (const Pair<int, uint32_t> &p : found) {
				bool want_primary = (p_z == 0) == (pass == 0);
				if ((p.first == 1) == want_primary && (!result || p.second < result)) {
					result = p.second;
				}
			}
		}
		return result;
	}

	bool buffer_create(Layer &p_layer, Buffer &r_buf, uint32_t p_fourcc) {
		const Size2i s = p_layer.config.source_size;
		drm_mode_create_dumb cd = {};
		cd.width = s.x;
		cd.height = s.y + 64; // Spare rows: the imported image may need more than pitch * height.
		cd.bpp = 32;
		if (drm.drmIoctl(fd, DRM_IOCTL_MODE_CREATE_DUMB, &cd) != 0) {
			ERR_FAIL_V_MSG(false, vformat("KMS: cannot create a %dx%d scanout buffer: %s", s.x, s.y, strerror(errno)));
		}
		r_buf.handle = cd.handle;
		r_buf.pitch = cd.pitch;
		r_buf.size = cd.size;
		ERR_FAIL_COND_V(drm.drmPrimeHandleToFD(fd, cd.handle, DRM_CLOEXEC | DRM_RDWR, &r_buf.prime_fd) != 0, false);
		uint32_t handles[4] = { cd.handle }, pitches[4] = { cd.pitch }, offsets[4] = { 0 };
		ERR_FAIL_COND_V_MSG(drm.drmModeAddFB2(fd, s.x, s.y, p_fourcc, handles, pitches, offsets, &r_buf.fb, 0) != 0, false, "KMS: the plane cannot scan out this buffer.");

		// Import into Vulkan as a linear-modifier image.
		VkSubresourceLayout plane_layout = {};
		plane_layout.rowPitch = cd.pitch;
		VkImageDrmFormatModifierExplicitCreateInfoEXT mod = { VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_EXPLICIT_CREATE_INFO_EXT };
		mod.drmFormatModifier = DRM_FORMAT_MOD_LINEAR;
		mod.drmFormatModifierPlaneCount = 1;
		mod.pPlaneLayouts = &plane_layout;
		VkExternalMemoryImageCreateInfo ext = { VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO };
		ext.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
		ext.pNext = &mod;
		VkImageCreateInfo ici = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
		ici.pNext = &ext;
		ici.imageType = VK_IMAGE_TYPE_2D;
		ici.format = VK_FORMAT_R8G8B8A8_UNORM;
		ici.extent = { uint32_t(s.x), uint32_t(s.y), 1 };
		ici.mipLevels = 1;
		ici.arrayLayers = 1;
		ici.samples = VK_SAMPLE_COUNT_1_BIT;
		ici.tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT;
		ici.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
		ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
		VkResult r = vkCreateImage(device, &ici, nullptr, &r_buf.image);
		ERR_FAIL_COND_V_MSG(r != VK_SUCCESS, false, vformat("Vulkan cannot create the scanout image (%d).", (int)r));
		VkMemoryRequirements req;
		vkGetImageMemoryRequirements(device, r_buf.image, &req);
		int dup_fd = fcntl(r_buf.prime_fd, F_DUPFD_CLOEXEC, 3);
		VkMemoryFdPropertiesKHR fdp = { VK_STRUCTURE_TYPE_MEMORY_FD_PROPERTIES_KHR };
		vkGetMemoryFdPropertiesKHR(device, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT, dup_fd, &fdp);
		uint32_t bits = req.memoryTypeBits & fdp.memoryTypeBits;
		if (!bits) {
			bits = req.memoryTypeBits;
		}
		VkImportMemoryFdInfoKHR imp = { VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR };
		imp.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
		imp.fd = dup_fd;
		VkMemoryAllocateInfo mai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
		mai.pNext = &imp;
		mai.allocationSize = req.size;
		mai.memoryTypeIndex = 0;
		while (!(bits & (1u << mai.memoryTypeIndex)) && mai.memoryTypeIndex < 31) {
			mai.memoryTypeIndex++;
		}
		r = vkAllocateMemory(device, &mai, nullptr, &r_buf.memory);
		ERR_FAIL_COND_V_MSG(r != VK_SUCCESS, false, vformat("Vulkan cannot import the scanout buffer (%d; need %d, have %d).", (int)r, (int)req.size, (int)r_buf.size));
		ERR_FAIL_COND_V(vkBindImageMemory(device, r_buf.image, r_buf.memory, 0) != VK_SUCCESS, false);

		BitField<RenderingDevice::TextureUsageBits> usage = {};
		usage.set_flag(RenderingDevice::TEXTURE_USAGE_CAN_COPY_TO_BIT);
		usage.set_flag(RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT);
		usage.set_flag(RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT);
		usage.set_flag(RenderingDevice::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT);
		r_buf.texture = RenderingDevice::get_singleton()->texture_create_from_extension(RenderingDevice::TEXTURE_TYPE_2D, RenderingDevice::DATA_FORMAT_R8G8B8A8_UNORM, RenderingDevice::TEXTURE_SAMPLES_1, usage, (uint64_t)r_buf.image, s.x, s.y, 1, 1, 1);
		return r_buf.texture.is_valid();
	}

	void buffer_free(Buffer &b) {
		RenderingDevice *rd = RenderingDevice::get_singleton();
		if (b.texture.is_valid() && rd) {
			rd->free_rid(b.texture);
		}
		if (b.image) {
			vkDestroyImage(device, b.image, nullptr);
		}
		if (b.memory) {
			vkFreeMemory(device, b.memory, nullptr);
		}
		if (b.fb) {
			drm.drmModeRmFB(fd, b.fb);
		}
		if (b.prime_fd >= 0) {
			close(b.prime_fd);
		}
		if (b.handle) {
			drm_mode_destroy_dumb dd = { b.handle };
			drm.drmIoctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &dd);
		}
		b = Buffer();
	}

	uint32_t fourcc_of(const LayerConfig &c) { return c.alpha ? DRM_FORMAT_ABGR8888 : DRM_FORMAT_XBGR8888; }

	bool allocate(Layer &l) {
		l.buffers.resize(settings.buffers);
		for (int i = 0; i < l.buffers.size(); i++) {
			if (!buffer_create(l, l.buffers.write[i], fourcc_of(l.config))) {
				return false;
			}
		}
		l.next = 0;
		l.acquired = l.held = l.committed = l.scanout = -1;
		return true;
	}

	void release(Layer &l) {
		if (device) {
			vkDeviceWaitIdle(device);
		}
		for (int i = 0; i < l.buffers.size(); i++) {
			buffer_free(l.buffers.write[i]);
		}
		l.buffers.clear();
	}
};

PresentBackendKMS *PresentBackendKMS::create(const Settings &p_settings, String &r_error) {
	PresentBackendKMS *b = memnew(PresentBackendKMS);
	b->impl = memnew(Impl);
	Impl *m = b->impl;
	m->settings = p_settings;
	RenderingDevice *rd = RenderingDevice::get_singleton();
	if (!m->drm.load()) {
		r_error = "libdrm.so.2 not found";
	} else if (!rd) {
		r_error = "no rendering device";
	} else if (!(m->device = (VkDevice)rd->get_driver_resource(RenderingDevice::DRIVER_RESOURCE_LOGICAL_DEVICE))) {
		r_error = "not the Vulkan driver";
	} else if (m->open_device(r_error) && m->pick_output(r_error)) {
		return b;
	}
	memdelete(b);
	return nullptr;
}

Size2i PresentBackendKMS::get_output_size() const {
	return Size2i(impl->mode.hdisplay, impl->mode.vdisplay);
}

int PresentBackendKMS::layer_create(const LayerConfig &p_config) {
	for (int i = 0; i < 4; i++) {
		Impl::Layer &l = impl->layers[i];
		if (l.used) {
			continue;
		}
		l.config = p_config;
		uint32_t plane = impl->pick_plane(p_config.z_order, impl->fourcc_of(p_config));
		ERR_FAIL_COND_V_MSG(!plane, -1, "KMS: no free plane for the layer.");
		l.plane = plane;
		l.used = true;
		if (!impl->allocate(l)) {
			impl->release(l);
			l.used = false;
			return -1;
		}
		l.geometry_dirty = true;
		print_line(vformat("present layers (kms): layer '%s' %dx%d -> plane %d, %dx%d at (%d,%d)", p_config.name, p_config.source_size.x, p_config.source_size.y, plane, p_config.dest_rect.size.x, p_config.dest_rect.size.y, p_config.dest_rect.position.x, p_config.dest_rect.position.y));
		return i;
	}
	return -1;
}

void PresentBackendKMS::layer_free(int p_layer) {
	impl->release(impl->layers[p_layer]);
	impl->layers[p_layer].used = false;
}

bool PresentBackendKMS::layer_set_source_size(int p_layer, const Size2i &p_size) {
	Impl::Layer &l = impl->layers[p_layer];
	impl->release(l);
	l.config.source_size = p_size;
	l.geometry_dirty = true;
	return impl->allocate(l);
}

void PresentBackendKMS::layer_set_dest_rect(int p_layer, const Rect2i &p_rect) {
	Impl::Layer &l = impl->layers[p_layer];
	if (l.config.dest_rect != p_rect) {
		l.config.dest_rect = p_rect;
		l.geometry_dirty = true;
	}
}

RID PresentBackendKMS::layer_acquire(int p_layer) {
	Impl::Layer &l = impl->layers[p_layer];
	const int n = l.buffers.size();
	for (int tries = 0; tries < n; tries++) {
		int i = (l.next + tries) % n;
		if (i != l.held && i != l.committed && i != l.scanout) {
			l.next = (i + 1) % n;
			l.acquired = i;
			return l.buffers[i].texture;
		}
	}
	return RID();
}

void PresentBackendKMS::present() {
	Impl &m = *impl;
	m.frames++;
	if (m.settings.dump_every > 0 && m.frames % m.settings.dump_every == 0) {
		m.dump_layers(m.frames);
	}
	// Frame N-1's buffers go to the display now (its GPU work was submitted a frame ago, and the kernel
	// waits for it); the buffers filled this frame become the held ones.
	bool any = false;
	Impl::Layer *committing[4] = {};
	for (int i = 0; i < 4; i++) {
		Impl::Layer &l = m.layers[i];
		if (!l.used) {
			continue;
		}
		int to_show = l.held;
		l.held = l.acquired;
		l.acquired = -1;
		if (to_show >= 0) {
			l.scanout = l.committed;
			l.committed = to_show;
		} else if (!(l.geometry_dirty && l.committed >= 0)) {
			continue;
		}
		l.fb_to_show = l.buffers[l.committed].fb;
		committing[i] = &l;
		any = true;
	}
	if (!any) {
		return;
	}
	m.wait_flip();
	drmModeAtomicReq *req = m.drm.drmModeAtomicAlloc();
	auto add = [&](uint32_t obj, uint32_t type, const char *name, uint64_t value) {
		uint32_t id = m.prop(obj, type, name);
		if (id) {
			m.drm.drmModeAtomicAddProperty(req, obj, id, value);
		}
	};
	if (!m.modeset_done) {
		add(m.connector_id, DRM_MODE_OBJECT_CONNECTOR, "CRTC_ID", m.crtc_id);
		add(m.crtc_id, DRM_MODE_OBJECT_CRTC, "MODE_ID", m.mode_blob);
		add(m.crtc_id, DRM_MODE_OBJECT_CRTC, "ACTIVE", 1);
	}
	for (int i = 0; i < 4; i++) {
		Impl::Layer *l = committing[i];
		if (!l) {
			continue;
		}
		add(l->plane, DRM_MODE_OBJECT_PLANE, "FB_ID", l->fb_to_show);
		if (l->geometry_dirty || !m.modeset_done) {
			add(l->plane, DRM_MODE_OBJECT_PLANE, "CRTC_ID", m.crtc_id);
			add(l->plane, DRM_MODE_OBJECT_PLANE, "SRC_X", 0);
			add(l->plane, DRM_MODE_OBJECT_PLANE, "SRC_Y", 0);
			add(l->plane, DRM_MODE_OBJECT_PLANE, "SRC_W", uint64_t(l->config.source_size.x) << 16);
			add(l->plane, DRM_MODE_OBJECT_PLANE, "SRC_H", uint64_t(l->config.source_size.y) << 16);
			add(l->plane, DRM_MODE_OBJECT_PLANE, "CRTC_X", int64_t(l->config.dest_rect.position.x));
			add(l->plane, DRM_MODE_OBJECT_PLANE, "CRTC_Y", int64_t(l->config.dest_rect.position.y));
			add(l->plane, DRM_MODE_OBJECT_PLANE, "CRTC_W", l->config.dest_rect.size.x);
			add(l->plane, DRM_MODE_OBJECT_PLANE, "CRTC_H", l->config.dest_rect.size.y);
			add(l->plane, DRM_MODE_OBJECT_PLANE, "pixel blend mode", m.enum_value(l->plane, DRM_MODE_OBJECT_PLANE, "pixel blend mode", l->config.alpha ? "Pre-multiplied" : "None", 0));
			l->geometry_dirty = false;
		}
	}
	uint32_t flags = m.modeset_done ? (DRM_MODE_ATOMIC_NONBLOCK | DRM_MODE_PAGE_FLIP_EVENT) : DRM_MODE_ATOMIC_ALLOW_MODESET;
	int r = m.drm.drmModeAtomicCommit(m.fd, req, flags, &m);
	m.drm.drmModeAtomicFree(req);
	if (r != 0) {
		ERR_PRINT_ONCE(vformat("KMS atomic commit failed (%d: %s).", r, strerror(-r)));
		return;
	}
	m.flip_pending = m.modeset_done;
	m.modeset_done = true;
}

void PresentBackendKMS::shutdown() {
	Impl &m = *impl;
	if (m.fd < 0) {
		return;
	}
	m.wait_flip();
	for (int i = 0; i < 4; i++) {
		if (m.layers[i].used) {
			m.print_plane_state(m.layers[i]);
		}
	}
	m.dump_layers();
	// Leave the display the way a clean client would: planes and CRTC switched off in one commit (so nothing
	// scans out of a buffer that is about to be freed), then DRM master dropped before the next owner starts.
	{
		drmModeAtomicReq *req = m.drm.drmModeAtomicAlloc();
		auto off = [&](uint32_t obj, uint32_t type, const char *name, uint64_t value) {
			uint32_t id = m.prop(obj, type, name);
			if (id) {
				m.drm.drmModeAtomicAddProperty(req, obj, id, value);
			}
		};
		for (int i = 0; i < 4; i++) {
			if (m.layers[i].used) {
				off(m.layers[i].plane, DRM_MODE_OBJECT_PLANE, "FB_ID", 0);
				off(m.layers[i].plane, DRM_MODE_OBJECT_PLANE, "CRTC_ID", 0);
			}
		}
		off(m.crtc_id, DRM_MODE_OBJECT_CRTC, "ACTIVE", 0);
		off(m.crtc_id, DRM_MODE_OBJECT_CRTC, "MODE_ID", 0);
		off(m.connector_id, DRM_MODE_OBJECT_CONNECTOR, "CRTC_ID", 0);
		int r = m.drm.drmModeAtomicCommit(m.fd, req, DRM_MODE_ATOMIC_ALLOW_MODESET, nullptr);
		m.drm.drmModeAtomicFree(req);
		print_line(vformat("present layers (kms): display switched off (%d)", r));
	}
	for (int i = 0; i < 4; i++) {
		if (m.layers[i].used) {
			m.release(m.layers[i]);
			m.layers[i].used = false;
		}
	}
	m.drm.drmModeDestroyPropertyBlob(m.fd, m.mode_blob);
	m.drm.drmDropMaster(m.fd);
	close(m.fd);
	m.fd = -1;
}

PresentBackendKMS::~PresentBackendKMS() {
	if (impl) {
		memdelete(impl);
	}
}
