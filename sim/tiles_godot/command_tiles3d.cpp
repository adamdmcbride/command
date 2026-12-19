// CommandTiles3D: OGC 3D Tiles drawn in Godot through cesium-native (TILES-1, TILES-2).
//
// cesium-native chooses, loads, decodes and frees tiles; this file gives it what an engine owes
// it (a task processor, local file access, renderer resources) and draws what it picks with
// RenderingServer instances. No network, no Cesium ion. Draws only: the game's ground stays the
// simulation's (sim/core).
//
// What it uses rather than makes:
//  - cesium-native: tile choice, glTF reading, meshopt and KHR_mesh_quantization decoding, KTX2
//    (Basis Universal) transcoding to ASTC, shared pictures (one copy of a face's picture for all
//    its tiles), KHR_texture_transform, S2 cells and their bounding volumes (the procedural
//    planet), GltfModifier (tiles rebuilt from new heights without reopening the tileset).
//  - s2geometry (through cesium-native's dependencies): the S2 cells' corners on the sphere.
//  - Godot: RenderingServer, Image/ImageTexture, StandardMaterial3D, any Material by name (the
//    game's own ground shader), Noise (FastNoiseLite) for the procedural planet's heights.
//  - sim/core's planet geometry (barsim::Planet::Direction): a changed tile's corners exactly
//    where the game has them.
//
// Positions are double until drawn: tile transforms and the origin (set_origin) are double, and
// only the difference is made float, so an Earth-sized world does not shake far from its centre.
//
//   var t = ClassDB.instantiate("CommandTiles3D"); t.tileset_path = "/abs/tileset.json"; add_child(t); t.open()
//   t.get_stats() -> {"shown", "loaded", "update_ms", "mesh_bytes", "texture_bytes", ...}

#include <Cesium3DTiles/BoundingVolume.h>
#include <Cesium3DTilesSelection/GltfModifier.h>
#include <Cesium3DTilesSelection/IPrepareRendererResources.h>
#include <Cesium3DTilesSelection/Tile.h>
#include <Cesium3DTilesSelection/TileLoadResult.h>
#include <Cesium3DTilesSelection/Tileset.h>
#include <Cesium3DTilesSelection/TilesetContentLoader.h>
#include <Cesium3DTilesSelection/TilesetExternals.h>
#include <Cesium3DTilesSelection/TilesetOptions.h>
#include <Cesium3DTilesSelection/ViewState.h>
#include <Cesium3DTilesSelection/ViewUpdateResult.h>
#include <CesiumAsync/AsyncSystem.h>
#include <CesiumAsync/IAssetAccessor.h>
#include <CesiumAsync/IAssetRequest.h>
#include <CesiumAsync/IAssetResponse.h>
#include <CesiumAsync/ITaskProcessor.h>
#include <CesiumGeometry/Axis.h>
#include <CesiumGeometry/BoundingSphere.h>
#include <CesiumGeometry/OrientedBoundingBox.h>
#include <CesiumGeometry/Transforms.h>
#include <CesiumGeospatial/Ellipsoid.h>
#include <CesiumGeospatial/S2CellBoundingVolume.h>
#include <CesiumGeospatial/S2CellID.h>
#include <CesiumGltf/AccessorView.h>
#include <CesiumGltf/ExtensionKhrTextureBasisu.h>
#include <CesiumGltf/ExtensionKhrTextureTransform.h>
#include <CesiumGltf/KhrTextureTransform.h>
#include <CesiumGltf/Model.h>
#include <CesiumGltfContent/GltfUtilities.h>
#include <CesiumGltfConverters/registerAllConverterTypes.h>
#include <CesiumImage/ImageAsset.h>
#include <CesiumImage/Ktx2TranscodeTargets.h>
#include <CesiumRasterOverlays/RasterOverlayTile.h>
#include <CesiumUtility/CreditSystem.h>
#include <CesiumUtility/IntrusivePointer.h>
#include <CesiumUtility/JsonValue.h>

#include <rapidjson/document.h>
#include <zstd.h>

#include <s2/s2cell.h>
#include <s2/s2cell_id.h>
#include <s2/s2coords.h>

#include <barsim/planet.h>

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/noise.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/godot.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <glm/glm.hpp>
#include <meshoptimizer.h>
#include <glm/gtc/matrix_transform.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using namespace godot;  // (godot::Vector2/3 written in full: s2geometry has global ones)
namespace C3 = Cesium3DTilesSelection;
namespace CA = CesiumAsync;
namespace CG = CesiumGltf;

namespace {

// microseconds, steady (godot::Time's singleton binding is freed at the core level's end, after which
// godot-cpp's deinitialize crashed in TILES-1's first run)
uint64_t usec() {
	return uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

// ---- tasks: a few worker threads ----------------------------------------------------------------
class Workers final : public CA::ITaskProcessor {
public:
	explicit Workers(int count) {
		for (int k = 0; k < count; ++k)
			threads_.emplace_back([this] { run(); });
	}
	~Workers() override {
		{ std::lock_guard<std::mutex> lock(mutex_); stop_ = true; }
		wake_.notify_all();
		for (auto& t : threads_) t.join();
	}
	void startTask(std::function<void()> f) override {
		{ std::lock_guard<std::mutex> lock(mutex_); jobs_.push_back(std::move(f)); }
		wake_.notify_one();
	}
private:
	void run() {
		for (;;) {
			std::function<void()> job;
			{
				std::unique_lock<std::mutex> lock(mutex_);
				wake_.wait(lock, [this] { return stop_ || !jobs_.empty(); });
				if (stop_ && jobs_.empty()) return;
				job = std::move(jobs_.front());
				jobs_.pop_front();
			}
			job();
		}
	}
	std::vector<std::thread> threads_;
	std::deque<std::function<void()>> jobs_;
	std::mutex mutex_;
	std::condition_variable wake_;
	bool stop_ = false;
};

// ---- files: local paths and file:// URLs only ---------------------------------------------------
class FileResponse final : public CA::IAssetResponse {
public:
	FileResponse(uint16_t status, std::vector<std::byte> bytes) : status_(status), bytes_(std::move(bytes)) {}
	uint16_t statusCode() const override { return status_; }
	std::string contentType() const override { return {}; }
	const CA::HttpHeaders& headers() const override { return headers_; }
	std::span<const std::byte> data() const override { return {bytes_.data(), bytes_.size()}; }
private:
	uint16_t status_;
	std::vector<std::byte> bytes_;
	CA::HttpHeaders headers_;
};

class FileRequest final : public CA::IAssetRequest {
public:
	FileRequest(std::string url, std::unique_ptr<FileResponse> response) : url_(std::move(url)), response_(std::move(response)) {}
	const std::string& method() const override { return method_; }
	const std::string& url() const override { return url_; }
	const CA::HttpHeaders& headers() const override { return headers_; }
	const CA::IAssetResponse* response() const override { return response_.get(); }
private:
	std::string method_ = "GET";
	std::string url_;
	CA::HttpHeaders headers_;
	std::unique_ptr<FileResponse> response_;
};

std::string path_of(const std::string& url) {
	std::string p = url.rfind("file://", 0) == 0 ? url.substr(7) : url;
	std::string out;                                   // %20 and the like
	for (size_t k = 0; k < p.size(); ++k) {
		if (p[k] == '%' && k + 2 < p.size()) {
			out.push_back(char(std::stoi(p.substr(k + 1, 2), nullptr, 16)));
			k += 2;
		} else {
			out.push_back(p[k]);
		}
	}
	return out;
}

class Files final : public CA::IAssetAccessor {
public:
	CA::Future<std::shared_ptr<CA::IAssetRequest>> get(const CA::AsyncSystem& async, const std::string& url, const std::vector<THeader>&) override {
		return async.runInWorkerThread([url]() -> std::shared_ptr<CA::IAssetRequest> {
			std::ifstream in(path_of(url), std::ios::binary);
			if (!in) return std::make_shared<FileRequest>(url, std::make_unique<FileResponse>(404, std::vector<std::byte>{}));
			in.seekg(0, std::ios::end);
			std::vector<std::byte> bytes(size_t(in.tellg()));
			in.seekg(0);
			in.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size()));
			return std::make_shared<FileRequest>(url, std::make_unique<FileResponse>(200, std::move(bytes)));
		});
	}
	CA::Future<std::shared_ptr<CA::IAssetRequest>> request(const CA::AsyncSystem& async, const std::string&, const std::string& url,
	                                                       const std::vector<THeader>& headers, const std::span<const std::byte>&) override {
		return get(async, url, headers);
	}
	void tick() noexcept override {}
};

// ---- a glTF model built in memory (the procedural planet, and changed tiles) --------------------
struct Arrays {
	std::vector<glm::vec3> positions, normals;
	std::vector<glm::vec2> uvs;                        // empty: none
	std::vector<glm::vec2> uv2s;                       // empty: none (flat ground: y is how far a skirt sinks)
	std::vector<glm::vec4> colors;                     // empty: none
	std::vector<uint32_t> indices;
};

template <class T>
int32_t add_view(CG::Model& m, const std::vector<T>& data, const std::string& type, int32_t component, bool index) {
	CG::Buffer& buffer = m.buffers.empty() ? m.buffers.emplace_back() : m.buffers.back();
	std::vector<std::byte>& bytes = buffer.cesium.data;
	while (bytes.size() % 4) bytes.push_back(std::byte{0});
	const size_t offset = bytes.size();
	bytes.resize(offset + data.size() * sizeof(T));
	std::memcpy(bytes.data() + offset, data.data(), data.size() * sizeof(T));
	buffer.byteLength = int64_t(bytes.size());
	CG::BufferView& view = m.bufferViews.emplace_back();
	view.buffer = int32_t(m.buffers.size() - 1);
	view.byteOffset = int64_t(offset);
	view.byteLength = int64_t(data.size() * sizeof(T));
	view.target = index ? CG::BufferView::Target::ELEMENT_ARRAY_BUFFER : CG::BufferView::Target::ARRAY_BUFFER;
	CG::Accessor& a = m.accessors.emplace_back();
	a.bufferView = int32_t(m.bufferViews.size() - 1);
	a.count = int64_t(data.size());
	a.componentType = component;
	a.type = type;
	return int32_t(m.accessors.size() - 1);
}

// a primitive with these arrays, appended to m (with a new buffer); its mesh index
int32_t add_mesh(CG::Model& m, const Arrays& g, int32_t material) {
	m.buffers.emplace_back();
	CG::MeshPrimitive prim;
	prim.attributes["POSITION"] = add_view(m, g.positions, CG::Accessor::Type::VEC3, CG::Accessor::ComponentType::FLOAT, false);
	if (!g.normals.empty()) prim.attributes["NORMAL"] = add_view(m, g.normals, CG::Accessor::Type::VEC3, CG::Accessor::ComponentType::FLOAT, false);
	if (!g.uvs.empty()) prim.attributes["TEXCOORD_0"] = add_view(m, g.uvs, CG::Accessor::Type::VEC2, CG::Accessor::ComponentType::FLOAT, false);
	if (!g.uv2s.empty()) prim.attributes["TEXCOORD_1"] = add_view(m, g.uv2s, CG::Accessor::Type::VEC2, CG::Accessor::ComponentType::FLOAT, false);
	if (!g.colors.empty()) prim.attributes["COLOR_0"] = add_view(m, g.colors, CG::Accessor::Type::VEC4, CG::Accessor::ComponentType::FLOAT, false);
	prim.indices = add_view(m, g.indices, CG::Accessor::Type::SCALAR, CG::Accessor::ComponentType::UNSIGNED_INT, true);
	prim.material = material;
	CG::Mesh& mesh = m.meshes.emplace_back();
	mesh.primitives.push_back(std::move(prim));
	return int32_t(m.meshes.size() - 1);
}

// a (side x side) grid's triangles, split from (1,0) to (0,1), and a skirt round its edge sunk by
// `sink` along each corner's own `down`: no cracks against a neighbour of another level
void grid_and_skirt(Arrays& g, int side, const std::vector<glm::vec3>& down, float sink, bool studio_land = false) {
	for (int r = 0; r + 1 < side; ++r)
		for (int c = 0; c + 1 < side; ++c) {
			uint32_t a = r * side + c, b = a + 1, d = a + side, e = d + 1;
			// Studio physics splits a cell from (0,0) to (1,1). Keep the original diagonal for game and planet tiles.
			if (studio_land) g.indices.insert(g.indices.end(), {a, b, e, a, e, d});
			else g.indices.insert(g.indices.end(), {a, b, d, b, e, d});
		}
	std::vector<uint32_t> ring;
	for (int c = 0; c < side; ++c) ring.push_back(c);
	for (int r = 1; r < side; ++r) ring.push_back(r * side + side - 1);
	for (int c = side - 2; c >= 0; --c) ring.push_back((side - 1) * side + c);
	for (int r = side - 2; r > 0; --r) ring.push_back(r * side);
	const uint32_t base = uint32_t(g.positions.size());
	for (uint32_t k : ring) {
		g.positions.push_back(g.positions[k] - down[k] * sink);
		if (!g.normals.empty()) g.normals.push_back(g.normals[k]);
		if (!g.uvs.empty()) g.uvs.push_back(g.uvs[k]);
		if (!g.uv2s.empty()) g.uv2s.push_back(glm::vec2(0.0f, sink));
		if (!g.colors.empty()) g.colors.push_back(g.colors[k]);
	}
	const uint32_t m = uint32_t(ring.size());
	for (uint32_t t = 0; t < m; ++t) {
		uint32_t u = ring[t], w = ring[(t + 1) % m], su = base + t, sw = base + (t + 1) % m;
		g.indices.insert(g.indices.end(), {u, su, w, w, su, sw});
	}
}

// ---- changed tiles: rebuilt from new heights by cesium-native's GltfModifier ----------------------
// A tile of planet_to_3dtiles.py names its node "face_level_x_y" and keeps face, level, x, y,
// skirt, cells and radius in the node's extras. Given that tile's 33 x 33 heights and normals
// (the game's, e.g. BarPlanetSim.tile_heights after a crater), its mesh is made again where the
// game has the ground; every other tile is left as it is. Applied to loaded tiles on trigger(),
// and to tiles loaded later as they arrive, so a change outlives the tile's unloading.
class HeightPatches final : public C3::GltfModifier {
public:
	struct Patch { std::vector<float> heights; std::vector<glm::vec3> normals; double deeper = 0.0; };

	void put(const std::string& name, Patch p) { std::lock_guard<std::mutex> lock(mutex_); patches_[name] = std::move(p); }
	void forget_all() { std::lock_guard<std::mutex> lock(mutex_); patches_.clear(); }
	size_t count() { std::lock_guard<std::mutex> lock(mutex_); return patches_.size(); }
	std::vector<std::string> rebuilt_names() { std::lock_guard<std::mutex> lock(mutex_); return {done_.begin(), done_.end()}; }
	std::atomic<int64_t> rebuilt{0};

	CA::Future<std::optional<C3::GltfModifierOutput>> apply(C3::GltfModifierInput&& in) override {
		std::optional<C3::GltfModifierOutput> none;
		const CG::Model& prev = in.previousModel;
		int named = -1;
		Patch patch;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			for (size_t k = 0; k < prev.nodes.size() && named < 0; ++k) {
				auto it = patches_.find(prev.nodes[k].name);
				if (it != patches_.end()) { named = int(k); patch = it->second; }
			}
		}
		if (named < 0) return in.asyncSystem.createResolvedFuture(std::move(none));
		const CesiumUtility::JsonValue& ex = prev.nodes[size_t(named)].extras.empty() ? CesiumUtility::JsonValue() : CesiumUtility::JsonValue(prev.nodes[size_t(named)].extras);
		auto num = [&](const char* key) { const auto* v = ex.getValuePtrForKey(key); return v ? v->getSafeNumberOrDefault<double>(0.0) : 0.0; };
		const int face = int(num("face")), level = int(num("level")), x = int(num("x")), y = int(num("y")), cells = int(num("cells"));
		const double radius = num("radius"), skirt = num("skirt");
		constexpr int SIDE = 33;
		if (cells <= 0 || patch.heights.size() != SIDE * SIDE) return in.asyncSystem.createResolvedFuture(std::move(none));
		barsim::Planet geo;
		geo.n = cells;
		const int step = cells / (32 << level);
		const glm::dmat4 to_model = glm::inverse(in.tileTransform);
		Arrays g;
		std::vector<glm::vec3> down;
		for (int r = 0; r < SIDE; ++r)
			for (int c = 0; c < SIDE; ++c) {
				const int i = x * 32 * step + c * step, j = y * 32 * step + r * step;
				const barsim::DVec3 d = geo.Direction(face, i, j);
				const double h = radius + patch.heights[size_t(r * SIDE + c)];
				const glm::dvec3 world(d.x * h, d.y * h, d.z * h);
				g.positions.push_back(glm::vec3(glm::dvec3(to_model * glm::dvec4(world, 1.0))));
				down.push_back(glm::vec3(glm::dvec3(to_model * glm::dvec4(d.x, d.y, d.z, 0.0))));
				if (patch.normals.size() == SIDE * SIDE)
					g.normals.push_back(glm::vec3(glm::dvec3(to_model * glm::dvec4(glm::dvec3(patch.normals[size_t(r * SIDE + c)]), 0.0))));
				g.uvs.push_back(glm::vec2(float(double(i) / cells), float(double(j) / cells)));
			}
		if (g.normals.empty()) {                       // none given: from the new shape
			for (int r = 0; r < SIDE; ++r)
				for (int c = 0; c < SIDE; ++c) {
					const glm::vec3 du = g.positions[size_t(r * SIDE + std::min(c + 1, SIDE - 1))] - g.positions[size_t(r * SIDE + std::max(c - 1, 0))];
					const glm::vec3 dv = g.positions[size_t(std::min(r + 1, SIDE - 1) * SIDE + c)] - g.positions[size_t(std::max(r - 1, 0) * SIDE + c)];
					glm::vec3 n = glm::cross(du, dv);
					const float length = glm::length(n);
					n = length > 1e-9f && std::isfinite(length) ? n / length : down[size_t(r * SIDE + c)];   // (no NaN where the shape folds)
					if (glm::dot(n, down[size_t(r * SIDE + c)]) < 0.0f) n = -n;
					g.normals.push_back(n);
				}
		}
		// a coarser neighbour cannot follow a change finer than its cells: the skirt goes as deep as
		// the change (else a crater opened a crack at a level seam, TILES-2)
		grid_and_skirt(g, SIDE, down, float(skirt + patch.deeper));
		CG::Model model = prev;
		// the material's texture transform was for the old, quantised UVs: these are plain
		int32_t material = 0;
		for (const auto& mesh : prev.meshes)
			for (const auto& p : mesh.primitives)
				if (p.material >= 0) material = p.material;
		if (material < int32_t(model.materials.size()) && model.materials[size_t(material)].pbrMetallicRoughness &&
		    model.materials[size_t(material)].pbrMetallicRoughness->baseColorTexture)
			model.materials[size_t(material)].pbrMetallicRoughness->baseColorTexture->extensions.erase(CG::ExtensionKhrTextureTransform::ExtensionName);
		const int32_t mesh = add_mesh(model, g, material);
		CG::Node& node = model.nodes[size_t(named)];
		node.mesh = mesh;
		node.children.clear();
		node.matrix = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
		node.translation = {0, 0, 0};
		node.rotation = {0, 0, 0, 1};
		node.scale = {1, 1, 1};
		if (!model.scenes.empty()) model.scenes[0].nodes = {named};
		model.scene = 0;
		rebuilt += 1;
		{ std::lock_guard<std::mutex> lock(mutex_); done_.insert(prev.nodes[size_t(named)].name); }
		return in.asyncSystem.createResolvedFuture(std::optional<C3::GltfModifierOutput>(C3::GltfModifierOutput{std::move(model)}));
	}

private:
	std::mutex mutex_;
	std::unordered_map<std::string, Patch> patches_;
	std::set<std::string> done_;
};

// a colour by height: sea, shore, grass, rock, snow, blended (a drawing of the heights, not a map)
glm::vec4 ground_color(double h, double sea, double amplitude) {
	if (h < sea) {
		const float deep = float(std::clamp((sea - h) / (amplitude * 0.5), 0.0, 1.0));
		return glm::mix(glm::vec4(0.10f, 0.32f, 0.52f, 1.0f), glm::vec4(0.03f, 0.10f, 0.26f, 1.0f), deep);
	}
	const float t = float(std::clamp((h - sea) / amplitude, 0.0, 1.0));
	const glm::vec4 stops[] = {{0.78f, 0.72f, 0.52f, 1.0f}, {0.24f, 0.42f, 0.17f, 1.0f}, {0.30f, 0.36f, 0.20f, 1.0f}, {0.45f, 0.39f, 0.32f, 1.0f}, {0.94f, 0.95f, 0.97f, 1.0f}};
	const float at[] = {0.0f, 0.04f, 0.25f, 0.45f, 0.65f};
	for (int k = 4; k > 0; --k)
		if (t >= at[k - 1]) return glm::mix(stops[k - 1], stops[k], std::clamp((t - at[k - 1]) / (at[k] - at[k - 1]), 0.0f, 1.0f));
	return stops[0];
}

// ---- a procedural planet of any size, on S2 cells -----------------------------------------------
// No files: cesium-native asks for a tile and it is made from heights, here and now. Tiles are S2
// cells (six faces, four children each), bounded by cesium-native's S2CellBoundingVolume; corners
// are placed by s2geometry; heights come from a Godot Noise (FastNoiseLite) the caller sets up.
// A drawing to show an Earth-sized world streaming, not the game's ground: a match on such a
// world needs the simulation to use the same height source (TILES-2 notes).
struct PlanetSpec {
	double radius = 6371000.0;
	double amplitude = 6000.0;                         // heights from -amplitude to +amplitude
	double feature = 400000.0;                         // noise unit, in metres
	double sea = 0.0;                                  // below it, sea
	int max_level = 21;
	Ref<Noise> noise;
};

class ProceduralPlanet final : public C3::TilesetContentLoader {
public:
	explicit ProceduralPlanet(PlanetSpec spec) : spec_(std::move(spec)), ellipsoid_(spec_.radius, spec_.radius, spec_.radius) {}

	static std::unique_ptr<C3::Tileset> create(const C3::TilesetExternals& externals, const C3::TilesetOptions& options, PlanetSpec spec) {
		auto loader = std::make_unique<ProceduralPlanet>(std::move(spec));
		auto root = std::make_unique<C3::Tile>(loader.get(), C3::TileID(), C3::TileEmptyContent{});
		root->setRefine(Cesium3DTiles::TileRefine::Replace);
		root->setUnconditionallyRefine();
		root->setBoundingVolume(CesiumGeometry::BoundingSphere(glm::dvec3(0.0), loader->spec_.radius + loader->spec_.amplitude));
		std::vector<C3::Tile> children;
		for (int f = 0; f < 6; ++f) loader->child(*root, children, S2CellId::FromFace(f));
		root->createChildTiles(std::move(children));
		return std::make_unique<C3::Tileset>(externals, std::move(loader), std::move(root), options);
	}

	CA::Future<C3::TileLoadResult> loadTileContent(const C3::TileLoadInput& input) override {
		const std::string* id = std::get_if<std::string>(&input.tile.getTileID());
		const uint64_t cell = id ? std::stoull(*id) : 0;
		const glm::dmat4 transform = input.tile.getTransform();
		const double error = input.tile.getGeometricError();
		auto accessor = input.pAssetAccessor;
		return input.asyncSystem.runInWorkerThread([this, cell, transform, error, accessor]() {
			return C3::TileLoadResult{model(cell, transform, error), CesiumGeometry::Axis::Z, std::nullopt, std::nullopt, std::nullopt,
			                          accessor, nullptr, {}, C3::TileLoadResultState::Success};
		});
	}

	C3::TileChildrenResult createTileChildren(const C3::Tile& tile, const CesiumGeospatial::Ellipsoid&) override {
		const std::string* id = std::get_if<std::string>(&tile.getTileID());
		if (!id) return C3::TileChildrenResult{{}, C3::TileLoadResultState::Failed};
		const S2CellId cell(std::stoull(*id));
		if (cell.level() >= spec_.max_level) return C3::TileChildrenResult{{}, C3::TileLoadResultState::Success};
		std::vector<C3::Tile> children;
		for (int k = 0; k < 4; ++k) child(tile, children, cell.child(k));
		return C3::TileChildrenResult{std::move(children), C3::TileLoadResultState::Success};
	}

	double height(const glm::dvec3& unit) const {
		if (spec_.noise.is_null()) return 0.0;
		const glm::dvec3 p = unit * (spec_.radius / spec_.feature);
		return spec_.amplitude * double(spec_.noise->get_noise_3d(float(p.x), float(p.y), float(p.z)));
	}

private:
	void child(const C3::Tile& parent, std::vector<C3::Tile>& out, const S2CellId& cell) const {
		C3::Tile& t = out.emplace_back(parent.getLoader());
		t.setTileID(std::to_string(cell.id()));
		t.setRefine(Cesium3DTiles::TileRefine::Replace);
		const S2Point c = cell.ToPoint();
		t.setTransform(glm::translate(glm::dmat4(1.0), glm::dvec3(c.x(), c.y(), c.z()) * spec_.radius));
		t.setBoundingVolume(CesiumGeospatial::S2CellBoundingVolume(CesiumGeospatial::S2CellID(cell.id()), -spec_.amplitude, spec_.amplitude, ellipsoid_));
		// what a tile leaves out: a tenth of its 32 cells' size (the sphere's bend between corners),
		// and the bumps finer than a cell, as tall as the noise is steep (amplitude per feature size)
		const double cell_size = spec_.radius * std::sqrt(S2Cell::AverageArea(cell.level())) / 32.0;
		const double bumps = std::min(spec_.amplitude, spec_.amplitude * cell_size / spec_.feature);
		t.setGeometricError(cell.level() >= spec_.max_level ? 0.0 : 0.1 * cell_size + bumps);
	}

	CG::Model model(uint64_t id, const glm::dmat4& transform, double error) const {
		constexpr int SIDE = 33;
		const S2Cell cell{S2CellId(id)};
		const R2Rect uv = cell.GetBoundUV();
		const glm::dvec3 center = glm::dvec3(transform[3]);
		Arrays g;
		std::vector<glm::dvec3> world(SIDE * SIDE);
		std::vector<glm::vec3> down(SIDE * SIDE);
		std::vector<double> heights(SIDE * SIDE);
		for (int r = 0; r < SIDE; ++r)
			for (int c = 0; c < SIDE; ++c) {
				const double u = uv.lo().x() + (uv.hi().x() - uv.lo().x()) * c / (SIDE - 1);
				const double v = uv.lo().y() + (uv.hi().y() - uv.lo().y()) * r / (SIDE - 1);
				const S2Point p = S2::FaceUVtoXYZ(cell.face(), u, v).Normalize();
				const glm::dvec3 unit(p.x(), p.y(), p.z());
				const double h = height(unit);
				heights[size_t(r * SIDE + c)] = h;
				world[size_t(r * SIDE + c)] = unit * (spec_.radius + std::max(h, spec_.sea));
				down[size_t(r * SIDE + c)] = glm::vec3(unit);
			}
		for (int r = 0; r < SIDE; ++r)
			for (int c = 0; c < SIDE; ++c) {
				const size_t k = size_t(r * SIDE + c);
				const glm::dvec3 du = world[size_t(r * SIDE + std::min(c + 1, SIDE - 1))] - world[size_t(r * SIDE + std::max(c - 1, 0))];
				const glm::dvec3 dv = world[size_t(std::min(r + 1, SIDE - 1) * SIDE + c)] - world[size_t(std::max(r - 1, 0) * SIDE + c)];
				glm::dvec3 n = glm::cross(du, dv);
				if (glm::dot(n, glm::dvec3(down[k])) < 0.0) n = -n;
				g.positions.push_back(glm::vec3(world[k] - center));
				g.normals.push_back(glm::vec3(glm::normalize(n)));
				const double h = heights[k];
				g.colors.push_back(ground_color(h, spec_.sea, spec_.amplitude));
			}
		grid_and_skirt(g, SIDE, down, float(std::max(error * 2.0, 2.0)));
		CG::Model m;
		m.asset.version = "2.0";
		m.extras["gltfUpAxis"] = CesiumUtility::JsonValue(std::underlying_type_t<CesiumGeometry::Axis>(CesiumGeometry::Axis::Z));  // as made: no turn
		CG::Material& material = m.materials.emplace_back();
		material.name = "procedural_ground";
		material.pbrMetallicRoughness = CG::MaterialPBRMetallicRoughness();
		material.pbrMetallicRoughness->metallicFactor = 0.0;
		material.pbrMetallicRoughness->roughnessFactor = 0.9;
		const int32_t mesh = add_mesh(m, g, 0);
		CG::Node& node = m.nodes.emplace_back();
		node.mesh = mesh;
		node.name = std::to_string(id);
		m.scenes.emplace_back().nodes.push_back(0);
		m.scene = 0;
		return m;
	}

	PlanetSpec spec_;
	CesiumGeospatial::Ellipsoid ellipsoid_;
};

// ---- a planet bundle's own tiles (tools/mapbundle, visual/tiles.json), read as they are -----------
// No export: the bundle's tile tree, bounds and errors are the tileset; a tile is its 33 x 33 heights
// and normals from visual/<package>/tiles.bin (zstd), or, where that file is not shipped (desktop
// packages leave the finer tiles out), made from the face's heights (set_face_heights) as
// command_planet_view_v1.gd makes them. Corners by barsim::Planet::Direction (sim/core), material
// face_<n> (the game gives its ground shader by that name), skirts as deep as the tile's error and
// 2, node names face_level_x_y with the extras HeightPatches reads (craters, from the game's heights).
struct BundleRow {
	std::string id, file, package;
	int face = 0, level = 0, x = 0, y = 0;
	glm::dvec3 center{0.0};
	double radius = 0.0, error = 0.0;
	int64_t offset = 0, bytes = 0, raw_bytes = 0;
	std::vector<std::string> children;
};

class PlanetBundle final : public C3::TilesetContentLoader {
public:
	static std::unique_ptr<PlanetBundle> read(const std::string& folder, bool detail, std::string& error) {
		std::ifstream in(folder + "/visual/tiles.json", std::ios::binary);
		if (!in) { error = "no visual/tiles.json"; return nullptr; }
		std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
		rapidjson::Document doc;
		doc.Parse(text.c_str(), text.size());
		if (doc.HasParseError() || !doc.IsObject() || !doc.HasMember("tiles")) { error = "visual/tiles.json unreadable"; return nullptr; }
		auto p = std::unique_ptr<PlanetBundle>(new PlanetBundle());
		p->folder_ = folder;
		p->detail_ = detail;
		p->cells_ = doc["cells"].GetInt();
		p->radius_ = doc["radius"].GetDouble();
		for (const auto& t : doc["tiles"].GetArray()) {
			BundleRow r;
			r.id = t["id"].GetString();
			r.face = t["face"].GetInt();
			r.level = t["level"].GetInt();
			r.x = t["x"].GetInt();
			r.y = t["y"].GetInt();
			const auto& c = t["bounds"]["center"];
			r.center = glm::dvec3(c[0].GetDouble(), c[1].GetDouble(), c[2].GetDouble());
			r.radius = t["bounds"]["radius"].GetDouble();
			r.error = t["geometric_error"].GetDouble();
			r.package = t["package"].GetString();
			r.file = t["content"]["file"].GetString();
			r.offset = t["content"]["offset"].GetInt64();
			r.bytes = t["content"]["bytes"].GetInt64();
			r.raw_bytes = t["content"]["raw_bytes"].GetInt64();
			for (const auto& k : t["children"].GetArray()) r.children.push_back(k.GetString());
			p->rows_[r.id] = std::move(r);
		}
		for (const auto& [id, r] : p->rows_) {
			if (!p->shipped_.count(r.file)) {
				std::ifstream f(folder + "/" + r.file, std::ios::binary);
				p->shipped_[r.file] = bool(f);
			}
		}
		return p;
	}

	static std::unique_ptr<C3::Tileset> create(const C3::TilesetExternals& externals, const C3::TilesetOptions& options, std::unique_ptr<PlanetBundle> loader) {
		auto root = std::make_unique<C3::Tile>(loader.get(), C3::TileID(), C3::TileEmptyContent{});
		root->setRefine(Cesium3DTiles::TileRefine::Replace);
		root->setUnconditionallyRefine();
		root->setBoundingVolume(CesiumGeometry::BoundingSphere(glm::dvec3(0.0), loader->radius_ * 1.5));
		std::vector<C3::Tile> faces;
		for (int f = 0; f < 6; ++f) {
			const std::string id = "alpha/" + std::to_string(f) + "/0/0/0";
			if (loader->rows_.count(id)) loader->child(*root, faces, loader->rows_.at(id));
		}
		root->createChildTiles(std::move(faces));
		return std::make_unique<C3::Tileset>(externals, std::move(loader), std::move(root), options);
	}

	// a face's (cells + 1)^2 heights above the radius, rows j, columns i (Bundle.layer("height", face))
	void set_face(int face, std::vector<float> heights) {
		std::lock_guard<std::mutex> lock(mutex_);
		if (face >= 0 && face < 6) faces_[size_t(face)] = std::make_shared<const std::vector<float>>(std::move(heights));
	}
	int cells() const { return cells_; }
	double radius() const { return radius_; }
	std::atomic<int64_t> made_from_heights{0};

	CA::Future<C3::TileLoadResult> loadTileContent(const C3::TileLoadInput& input) override {
		const std::string* id = std::get_if<std::string>(&input.tile.getTileID());
		auto accessor = input.pAssetAccessor;
		if (!id || !rows_.count(*id))
			return input.asyncSystem.createResolvedFuture(C3::TileLoadResult::createFailedResult(accessor, nullptr));
		const BundleRow row = rows_.at(*id);
		return input.asyncSystem.runInWorkerThread([this, row, accessor]() {
			std::optional<CG::Model> m = model(row);
			if (!m) return C3::TileLoadResult::createFailedResult(accessor, nullptr);
			return C3::TileLoadResult{std::move(*m), CesiumGeometry::Axis::Z, std::nullopt, std::nullopt, std::nullopt,
			                          accessor, nullptr, {}, C3::TileLoadResultState::Success};
		});
	}

	C3::TileChildrenResult createTileChildren(const C3::Tile& tile, const CesiumGeospatial::Ellipsoid&) override {
		const std::string* id = std::get_if<std::string>(&tile.getTileID());
		if (!id || !rows_.count(*id)) return C3::TileChildrenResult{{}, C3::TileLoadResultState::Failed};
		const BundleRow& row = rows_.at(*id);
		std::vector<C3::Tile> children;
		if (!row.children.empty() && (detail_ || rows_.at(row.children[0]).package == "base"))
			for (const auto& k : row.children)
				if (rows_.count(k)) child(tile, children, rows_.at(k));
		return C3::TileChildrenResult{std::move(children), C3::TileLoadResultState::Success};
	}

private:
	PlanetBundle() = default;

	void child(const C3::Tile& parent, std::vector<C3::Tile>& out, const BundleRow& r) const {
		C3::Tile& t = out.emplace_back(parent.getLoader());
		t.setTileID(r.id);
		t.setRefine(Cesium3DTiles::TileRefine::Replace);
		t.setTransform(glm::translate(glm::dmat4(1.0), r.center));
		t.setBoundingVolume(CesiumGeometry::BoundingSphere(r.center, r.radius));
		const bool leaf = r.children.empty() || !(detail_ || rows_.at(r.children[0]).package == "base");
		t.setGeometricError(leaf ? 0.0 : r.error);
	}

	// the tile's heights and normals: from its file, or from the face's heights
	bool ground(const BundleRow& r, std::vector<float>& h, std::vector<glm::vec3>& n) {
		constexpr int SIDE = 33;
		h.assign(SIDE * SIDE, 0.0f);
		n.assign(SIDE * SIDE, glm::vec3(0.0f));
		if (shipped_.at(r.file) || r.level == 0) {
			std::ifstream f(folder_ + "/" + r.file, std::ios::binary);
			std::vector<char> packed(size_t(r.bytes));
			if (!f.seekg(r.offset) || !f.read(packed.data(), r.bytes)) return false;
			std::vector<uint8_t> raw(size_t(r.raw_bytes));
			const size_t got = ZSTD_decompress(raw.data(), raw.size(), packed.data(), packed.size());
			if (ZSTD_isError(got) || got != size_t(SIDE * SIDE * 7)) return false;
			std::memcpy(h.data(), raw.data(), SIDE * SIDE * 4);
			for (int k = 0; k < SIDE * SIDE; ++k) {
				const uint8_t* c = raw.data() + SIDE * SIDE * 4 + k * 3;
				n[size_t(k)] = glm::normalize(glm::vec3(float(c[0]) - 128.0f, float(c[1]) - 128.0f, float(c[2]) - 128.0f));
			}
			return true;
		}
		std::array<std::shared_ptr<const std::vector<float>>, 6> faces;
		{ std::lock_guard<std::mutex> lock(mutex_); faces = faces_; }
		const int cells = cells_;
		const std::shared_ptr<const std::vector<float>> all = faces[size_t(r.face)];
		if (!all || all->size() != size_t((cells + 1) * (cells + 1))) return false;
		made_from_heights += 1;
		barsim::Planet geo;
		geo.n = cells;
		auto at_on = [&](int face, int i, int j) {
			i = std::clamp(i, 0, cells);
			j = std::clamp(j, 0, cells);
			const barsim::DVec3 d = geo.Direction(face, i, j);
			const double k = radius_ + (*faces[size_t(face)])[size_t(j * (cells + 1) + i)];
			return glm::dvec3(d.x * k, d.y * k, d.z * k);
		};
		auto at = [&](int i, int j) { return at_on(r.face, i, j); };
		// the four cells' triangles round corner (i, j) of a face, weighed by area
		auto corner_sum = [&](int face, int i, int j) {
			glm::dvec3 sum(0.0);
			for (int cj = j - 1; cj <= j; ++cj)
				for (int ci = i - 1; ci <= i; ++ci) {
					if (ci < 0 || cj < 0 || ci >= cells || cj >= cells) continue;
					const glm::dvec3 p00 = at_on(face, ci, cj), p10 = at_on(face, ci + 1, cj), p01 = at_on(face, ci, cj + 1), p11 = at_on(face, ci + 1, cj + 1);
					const glm::dvec3 one = glm::cross(p10 - p00, p01 - p00), two = glm::cross(p01 - p11, p10 - p11);
					const int ui = i - ci, vj = j - cj;
					sum += (ui == 0 && vj == 0) ? one : (ui == 1 && vj == 1) ? two : one + two;
				}
			return sum;
		};
		const int span = cells >> r.level, step = span / 32;
		std::array<barsim::PlanetCell, 3> copies;
		for (int y = 0; y < SIDE; ++y)
			for (int x = 0; x < SIDE; ++x) {
				const int i = r.x * span + x * step, j = r.y * span + y * step;
				h[size_t(y * SIDE + x)] = (*all)[size_t(j * (cells + 1) + i)];
				// as tools/mapbundle/sphere.py normals(), which made the shipped tiles: on a seam, the
				// triangles of every face that holds the corner (so both sides of an edge agree)
				glm::dvec3 sum(0.0);
				const bool seam = i == 0 || j == 0 || i == cells || j == cells;
				const int count = seam ? geo.Copies(r.face, i, j, copies) : 0;
				bool every_face = seam;
				for (int c = 0; c < count; ++c) {
					const auto& f = faces[size_t(copies[size_t(c)].face)];
					if (!f || f->size() != all->size()) every_face = false;
				}
				if (every_face)
					for (int c = 0; c < count; ++c) sum += corner_sum(copies[size_t(c)].face, copies[size_t(c)].i, copies[size_t(c)].j);
				else
					sum = corner_sum(r.face, i, j);
				glm::dvec3 normal = glm::length(sum) > 0.0 ? glm::normalize(sum) : glm::normalize(at(i, j));
				if (glm::dot(normal, at(i, j)) < 0.0) normal = -normal;
				// stored as the compiler stores a shipped tile's (round(n * 127 + 128) in a byte), so a
				// made tile draws exactly as the file's would
				const glm::dvec3 q(std::nearbyint(normal.x * 127.0 + 128.0) - 128.0, std::nearbyint(normal.y * 127.0 + 128.0) - 128.0, std::nearbyint(normal.z * 127.0 + 128.0) - 128.0);
				n[size_t(y * SIDE + x)] = glm::normalize(glm::vec3(float(q.x), float(q.y), float(q.z)));
			}
		return true;
	}

	std::optional<CG::Model> model(const BundleRow& r) {
		constexpr int SIDE = 33;
		std::vector<float> h;
		std::vector<glm::vec3> n;
		if (!ground(r, h, n)) return std::nullopt;
		barsim::Planet geo;
		geo.n = cells_;
		const int span = cells_ >> r.level, step = span / 32;
		Arrays g;
		std::vector<glm::vec3> down;
		for (int y = 0; y < SIDE; ++y)
			for (int x = 0; x < SIDE; ++x) {
				const int i = r.x * span + x * step, j = r.y * span + y * step;
				const barsim::DVec3 d = geo.Direction(r.face, i, j);
				const double k = radius_ + h[size_t(y * SIDE + x)];
				g.positions.push_back(glm::vec3(glm::dvec3(d.x * k, d.y * k, d.z * k) - r.center));
				g.normals.push_back(n[size_t(y * SIDE + x)]);
				g.uvs.push_back(glm::vec2(float(double(i) / cells_), float(double(j) / cells_)));
				down.push_back(glm::vec3(float(d.x), float(d.y), float(d.z)));
			}
		const double skirt = r.error + 2.0;           // as our view: no gap to a neighbour of another level
		grid_and_skirt(g, SIDE, down, float(skirt));
		CG::Model m;
		m.asset.version = "2.0";
		m.extras["gltfUpAxis"] = CesiumUtility::JsonValue(std::underlying_type_t<CesiumGeometry::Axis>(CesiumGeometry::Axis::Z));
		CG::Material& material = m.materials.emplace_back();
		material.name = "face_" + std::to_string(r.face);
		material.pbrMetallicRoughness = CG::MaterialPBRMetallicRoughness();
		material.pbrMetallicRoughness->baseColorFactor = {0.55, 0.52, 0.47, 1.0};
		material.pbrMetallicRoughness->metallicFactor = 0.0;
		material.pbrMetallicRoughness->roughnessFactor = 0.9;
		const int32_t mesh = add_mesh(m, g, 0);
		CG::Node& node = m.nodes.emplace_back();
		node.mesh = mesh;
		node.name = std::to_string(r.face) + "_" + std::to_string(r.level) + "_" + std::to_string(r.x) + "_" + std::to_string(r.y);
		CesiumUtility::JsonValue::Object ex;
		ex["face"] = CesiumUtility::JsonValue(int64_t(r.face));
		ex["level"] = CesiumUtility::JsonValue(int64_t(r.level));
		ex["x"] = CesiumUtility::JsonValue(int64_t(r.x));
		ex["y"] = CesiumUtility::JsonValue(int64_t(r.y));
		ex["skirt"] = CesiumUtility::JsonValue(skirt);
		ex["cells"] = CesiumUtility::JsonValue(int64_t(cells_));
		ex["radius"] = CesiumUtility::JsonValue(radius_);
		node.extras = ex;
		m.scenes.emplace_back().nodes.push_back(0);
		m.scene = 0;
		return m;
	}

	std::string folder_;
	bool detail_ = true;
	int cells_ = 0;
	double radius_ = 0.0;
	std::map<std::string, BundleRow> rows_;
	std::map<std::string, bool> shipped_;
	std::mutex mutex_;
	std::array<std::shared_ptr<const std::vector<float>>, 6> faces_;
};

// ---- a flat map's ground: a quadtree over its corner heights ------------------------------------
// The map's (width+1) x (height+1) corner heights (rows z, columns x; elmos), squares of `square`
// elmos. A tile is 32 x 32 of its own cells (one square at the finest level); its error is how far
// its corners stray from the coarser tile's surface; its box spans its lowest and highest corner.
// Made in the game's own frame (x east, y up, z south), drawn with the material named flat_ground:
// command_sim_terrain_v1.gd's ground shader, which sets each vertex's height from the live height
// texture itself (craters and levelled ground show with no rebuilding) and sinks a skirt by its
// UV2.y. The heights here are for choosing and bounding tiles.
class FlatGround final : public C3::TilesetContentLoader {
public:
	// a tile is CELLS x CELLS of its own cells, as our own chunks (CHUNK_SQUARES): with Godot's levels
	// of detail on each tile, 128 drew fewer triangles and fewer draw calls than our chunks on
	// Forward+, Mobile and Compatibility alike (32 and 64 drew more calls: ground_ab_v1.gd)
	static constexpr int CELLS = 128;

	FlatGround(int w, int h, double square, std::vector<float> heights, bool studio_land) :
	    w_(w - 1), h_(h - 1), square_(square), heights_(std::move(heights)), studio_land_(studio_land) {
		top_ = CELLS;
		while (top_ < std::max(w_, h_)) top_ *= 2;
	}

	static std::unique_ptr<C3::Tileset> create(const C3::TilesetExternals& externals, const C3::TilesetOptions& options, std::unique_ptr<FlatGround> loader) {
		auto root = std::make_unique<C3::Tile>(loader.get(), C3::TileID(), C3::TileEmptyContent{});
		root->setRefine(Cesium3DTiles::TileRefine::Replace);
		root->setUnconditionallyRefine();
		root->setBoundingVolume(loader->box(0, 0, loader->top_));
		std::vector<C3::Tile> first;
		loader->child(*root, first, 0, 0, loader->top_);
		root->createChildTiles(std::move(first));
		return std::make_unique<C3::Tileset>(externals, std::move(loader), std::move(root), options);
	}

	CA::Future<C3::TileLoadResult> loadTileContent(const C3::TileLoadInput& input) override {
		const std::string* id = std::get_if<std::string>(&input.tile.getTileID());
		auto accessor = input.pAssetAccessor;
		int x0 = 0, z0 = 0, size = 0;
		if (!id || std::sscanf(id->c_str(), "flat/%d/%d/%d", &x0, &z0, &size) != 3)
			return input.asyncSystem.createResolvedFuture(C3::TileLoadResult::createFailedResult(accessor, nullptr));
		const double error = input.tile.getGeometricError();
		return input.asyncSystem.runInWorkerThread([this, x0, z0, size, error, accessor]() {
			return C3::TileLoadResult{model(x0, z0, size, error), CesiumGeometry::Axis::Z, std::nullopt, std::nullopt, std::nullopt,
			                          accessor, nullptr, {}, C3::TileLoadResultState::Success};
		});
	}

	C3::TileChildrenResult createTileChildren(const C3::Tile& tile, const CesiumGeospatial::Ellipsoid&) override {
		const std::string* id = std::get_if<std::string>(&tile.getTileID());
		int x0 = 0, z0 = 0, size = 0;
		if (!id || std::sscanf(id->c_str(), "flat/%d/%d/%d", &x0, &z0, &size) != 3) return C3::TileChildrenResult{{}, C3::TileLoadResultState::Failed};
		std::vector<C3::Tile> children;
		if (size > CELLS) {
			const int half = size / 2;
			for (int k = 0; k < 4; ++k) {
				const int cx = x0 + (k % 2) * half, cz = z0 + (k / 2) * half;
				if (cx < w_ && cz < h_) child(tile, children, cx, cz, half);
			}
		}
		return C3::TileChildrenResult{std::move(children), C3::TileLoadResultState::Success};
	}

private:
	float at(int x, int z) const { return heights_[size_t(std::clamp(z, 0, h_) * (w_ + 1) + std::clamp(x, 0, w_))]; }

	void range(int x0, int z0, int size, float& low, float& high) const {
		low = 1e30f, high = -1e30f;
		for (int z = z0; z <= std::min(z0 + size, h_); ++z)
			for (int x = x0; x <= std::min(x0 + size, w_); ++x) {
				const float v = at(x, z);
				low = std::min(low, v);
				high = std::max(high, v);
			}
	}

	Cesium3DTiles::BoundingVolume box(int x0, int z0, int size) const {
		float low, high;
		range(x0, z0, size, low, high);
		const double x1 = std::min(x0 + size, w_), z1 = std::min(z0 + size, h_);
		const glm::dvec3 lo(x0 * square_, low, z0 * square_), hi(x1 * square_, high, z1 * square_);
		const glm::dvec3 half = (hi - lo) * 0.5 + glm::dvec3(0.5);
		return CesiumGeometry::OrientedBoundingBox((lo + hi) * 0.5, glm::dmat3(half.x, 0, 0, 0, half.y, 0, 0, 0, half.z));
	}

	// how far the corners of this tile stray from what its CELLS x CELLS cells show
	double error(int x0, int z0, int size) const {
		const int step = size / CELLS;
		if (step <= 1) return 0.0;
		double worst = 0.0;
		for (int z = z0; z <= std::min(z0 + size, h_); ++z)
			for (int x = x0; x <= std::min(x0 + size, w_); ++x) {
				const int cx = x0 + (x - x0) / step * step, cz = z0 + (z - z0) / step * step;
				const double fx = double(x - cx) / step, fz = double(z - cz) / step;
				const double a = at(cx, cz), b = at(cx + step, cz), c = at(cx, cz + step), d = at(cx + step, cz + step);
				const double shown = studio_land_
				    ? (fz > fx ? a + (c - a) * fz + (d - c) * fx : a + (b - a) * fx + (d - b) * fz)
				    : (fx + fz < 1.0 ? a + (b - a) * fx + (c - a) * fz : d + (c - d) * (1.0 - fx) + (b - d) * (1.0 - fz));
				worst = std::max(worst, std::abs(double(at(x, z)) - shown));
			}
		return worst;
	}

	void child(const C3::Tile& parent, std::vector<C3::Tile>& out, int x0, int z0, int size) const {
		C3::Tile& t = out.emplace_back(parent.getLoader());
		t.setTileID("flat/" + std::to_string(x0) + "/" + std::to_string(z0) + "/" + std::to_string(size));
		t.setRefine(Cesium3DTiles::TileRefine::Replace);
		t.setTransform(glm::translate(glm::dmat4(1.0), glm::dvec3(x0 * square_, 0.0, z0 * square_)));
		t.setBoundingVolume(box(x0, z0, size));
		// what a tile leaves out, and at least a cell's worth of slope a little (no error 0 above the finest)
		t.setGeometricError(size <= CELLS ? 0.0 : std::max(error(x0, z0, size), 0.25 * square_ * (size / CELLS)));
	}

	CG::Model model(int x0, int z0, int size, double error) const {
		constexpr int SIDE = CELLS + 1;
		const int step = size / CELLS;
		Arrays g;
		std::vector<glm::vec3> down(SIDE * SIDE, glm::vec3(0.0f, 1.0f, 0.0f));
		for (int r = 0; r < SIDE; ++r)
			for (int c = 0; c < SIDE; ++c) {
				const int x = std::min(x0 + c * step, w_), z = std::min(z0 + r * step, h_);
				g.positions.push_back(glm::vec3(float((x - x0) * square_), at(x, z), float((z - z0) * square_)));
				g.normals.push_back(glm::vec3(0.0f, 1.0f, 0.0f));   // (the shader makes its own)
				g.uv2s.push_back(glm::vec2(0.0f));
			}
		grid_and_skirt(g, SIDE, down, float(std::max(error * 2.0 + 2.0, 4.0)), studio_land_);
		// glTF is counter-clockwise from the front; with y up and z south, our rows run the other way
		for (size_t k = 0; k + 2 < g.indices.size(); k += 3) std::swap(g.indices[k + 1], g.indices[k + 2]);
		CG::Model m;
		m.asset.version = "2.0";
		m.extras["gltfUpAxis"] = CesiumUtility::JsonValue(std::underlying_type_t<CesiumGeometry::Axis>(CesiumGeometry::Axis::Z));
		CG::Material& material = m.materials.emplace_back();
		material.name = "flat_ground";
		const int32_t mesh = add_mesh(m, g, 0);
		CG::Node& node = m.nodes.emplace_back();
		node.mesh = mesh;
		m.scenes.emplace_back().nodes.push_back(0);
		m.scene = 0;
		return m;
	}

	int w_, h_, top_ = 32;
	double square_;
	std::vector<float> heights_;
	bool studio_land_;
};

// ---- renderer resources: arrays on a worker, a mesh, textures and an instance on the main thread -
struct Picture {                                       // one image (shared by many tiles)
	CesiumUtility::IntrusivePointer<CesiumImage::ImageAsset> asset;
	bool srgb = true;
};

struct Surface {
	PackedVector3Array positions;
	PackedVector3Array normals;
	PackedVector2Array uvs;
	PackedVector2Array uv2s;
	PackedColorArray colors;
	PackedInt32Array indices;
	Dictionary lods;                                   // Godot's levels of detail: error (world units) -> indices
	int64_t lod_indices = 0;                           // (their bytes)
	glm::dmat4 transform;                              // model -> tileset frame
	std::string material_name;
	Color base_color = Color(1, 1, 1, 1);
	double roughness = 0.9, metallic = 0.0;
	std::optional<Picture> picture;
};
// Godot's own levels of detail for a tile, as our chunks have (SceneDetail.lods_of): each about half
// the triangles of the last, keyed by the error it makes in world units, which is what Godot weighs
// against the screen (mesh_lod_threshold) for the colour and shadow passes alike. The open edge and
// the ring beside it stay where they are: the skirt and the tile's edge, so neighbours keep meeting.
void add_lods(Surface& s) {
	const size_t nv = size_t(s.positions.size()), ni = size_t(s.indices.size());
	std::vector<float> xyz(nv * 3);
	for (size_t k = 0; k < nv; ++k) {
		xyz[k * 3] = s.positions[int64_t(k)].x;
		xyz[k * 3 + 1] = s.positions[int64_t(k)].y;
		xyz[k * 3 + 2] = s.positions[int64_t(k)].z;
	}
	std::vector<unsigned int> in(ni);
	for (size_t k = 0; k < ni; ++k) in[k] = unsigned(s.indices[int64_t(k)]);
	std::map<std::pair<unsigned, unsigned>, int> edges;
	for (size_t t = 0; t + 2 < ni; t += 3)
		for (int e = 0; e < 3; ++e) {
			unsigned a = in[t + e], b = in[t + (e + 1) % 3];
			edges[{std::min(a, b), std::max(a, b)}] += 1;
		}
	std::vector<unsigned char> edge(nv, 0), lock(nv, 0);
	for (const auto& [ab, n] : edges)
		if (n == 1) edge[ab.first] = edge[ab.second] = 1;
	for (size_t t = 0; t + 2 < ni; t += 3)
		if (edge[in[t]] || edge[in[t + 1]] || edge[in[t + 2]]) lock[in[t]] = lock[in[t + 1]] = lock[in[t + 2]] = 1;
	const float scale = meshopt_simplifyScale(xyz.data(), nv, 12);
	std::vector<unsigned int> out(ni);
	size_t last = ni;
	for (size_t target = ni / 2 / 3 * 3; target >= 36; target = target / 2 / 3 * 3) {
		float err = 0.0f;
		const size_t n = meshopt_simplifyWithAttributes(out.data(), in.data(), ni, xyz.data(), nv, 12, nullptr, 0, nullptr, 0,
		                                                lock.data(), target, FLT_MAX, 0, &err);
		if (n < 3 || n >= last * 3 / 4) break;
		PackedInt32Array lod;
		lod.resize(int64_t(n));
		for (size_t k = 0; k < n; ++k) lod.set(int64_t(k), int32_t(out[k]));
		s.lods[std::max(err * scale, 1e-4f)] = lod;
		s.lod_indices += int64_t(n) * 4;
		last = n;
	}
}

struct LoadResult { std::vector<Surface> surfaces; int64_t bytes = 0; };
struct Drawn {
	int64_t triangles = 0;
	bool placed = false;                               // put and shown by refresh() since it was made
	std::vector<RID> meshes;
	std::vector<RID> instances;
	std::vector<RID> shadow_meshes;                    // (may hold empty RIDs: no coarser shadow for that surface)
	std::vector<RID> shadow_instances;
	std::vector<glm::dmat4> transforms;
	std::vector<const CesiumImage::ImageAsset*> pictures;
	std::vector<std::string> names;                    // the surfaces' material names
	int64_t bytes = 0;
};

struct TextureUse { Ref<ImageTexture> texture; Ref<StandardMaterial3D> material; CesiumUtility::IntrusivePointer<CesiumImage::ImageAsset> asset; int users = 0; int64_t bytes = 0; };

struct Shared {                                        // what the node and the resources both see
	RID scenario;
	Ref<Material> fallback;                            // `material`: for tiles with no material of their own
	Dictionary by_name;                                // `materials`: material name -> Material
	Transform3D node_to_world;
	glm::dvec3 origin{0.0};
	// shadows: none, or cast by a coarser copy of each tile (as command_map_ground_extras_v1.gd's
	// cheap_shadows does for our own chunks), or by the tiles themselves
	bool cast_shadows = true;
	bool cheap_shadows = true;
	uint32_t layers = 1;                               // `layers`: the render layers of every tile
	std::atomic<int64_t> mesh_bytes{0};
	int64_t texture_bytes = 0;
	double main_thread_ms = 0.0;
	int loaded = 0;
	int64_t made_total = 0, freed_total = 0;
	std::unordered_map<const CesiumImage::ImageAsset*, TextureUse> textures;   // main thread only
	std::map<std::tuple<float, float, float, float, double>, Ref<StandardMaterial3D>> plain;  // main thread only
};

Transform3D to_godot(const glm::dmat4& m) {
	return Transform3D(Basis(real_t(m[0][0]), real_t(m[1][0]), real_t(m[2][0]),
	                         real_t(m[0][1]), real_t(m[1][1]), real_t(m[2][1]),
	                         real_t(m[0][2]), real_t(m[1][2]), real_t(m[2][2])),
	                   godot::Vector3(real_t(m[3][0]), real_t(m[3][1]), real_t(m[3][2])));
}

// a surface's shadow casting: by its coarse copy, by itself, or not at all
void shadows_of(const Shared& s, const struct Drawn& d, size_t k);

// the drawn place: the tile's transform less the origin, in double, then float
Transform3D placed(const Shared& s, const glm::dmat4& m) {
	glm::dmat4 shifted = m;
	shifted[3] = glm::dvec4(glm::dvec3(m[3]) - s.origin, 1.0);
	return s.node_to_world * to_godot(shifted);
}

// a glTF picture as a Godot image: plain RGBA/RGB, or ASTC/BC7/ETC2 as cesium-native transcoded it
Ref<Image> image_of(const CesiumImage::ImageAsset& a, int64_t& bytes) {
	using F = CesiumImage::GpuCompressedPixelFormat;
	Image::Format format;
	switch (a.compressedPixelFormat) {
	case F::NONE: format = a.channels == 4 ? Image::FORMAT_RGBA8 : a.channels == 3 ? Image::FORMAT_RGB8 : a.channels == 2 ? Image::FORMAT_RG8 : Image::FORMAT_R8; break;
	case F::ASTC_4x4_RGBA: format = Image::FORMAT_ASTC_4x4; break;
	case F::BC7_RGBA: format = Image::FORMAT_BPTC_RGBA; break;
	case F::BC3_RGBA: format = Image::FORMAT_DXT5; break;
	case F::BC1_RGB: format = Image::FORMAT_DXT1; break;
	case F::ETC2_RGBA: format = Image::FORMAT_ETC2_RGBA8; break;
	case F::ETC1_RGB: format = Image::FORMAT_ETC; break;
	default: return Ref<Image>();
	}
	if (a.bytesPerChannel != 1 && a.compressedPixelFormat == F::NONE) return Ref<Image>();
	PackedByteArray data;
	bool mipmaps = false;
	if (a.mipPositions.size() > 1) {                   // all levels, largest first, as Godot wants them
		int expected = 1;
		for (int w = a.width, h = a.height; w > 1 || h > 1; w = std::max(1, w / 2), h = std::max(1, h / 2)) ++expected;
		if (int(a.mipPositions.size()) == expected) {
			mipmaps = true;
			for (const auto& m : a.mipPositions) {
				const int64_t at = data.size();
				data.resize(at + int64_t(m.byteSize));
				std::memcpy(data.ptrw() + at, a.pixelData.data() + m.byteOffset, m.byteSize);
			}
		}
	}
	if (!mipmaps) {
		const size_t size = a.mipPositions.empty() ? a.pixelData.size() : a.mipPositions[0].byteSize;
		const size_t offset = a.mipPositions.empty() ? 0 : a.mipPositions[0].byteOffset;
		data.resize(int64_t(size));
		std::memcpy(data.ptrw(), a.pixelData.data() + offset, size);
	}
	Ref<Image> image = Image::create_from_data(a.width, a.height, mipmaps, format, data);
	if (image.is_valid() && !mipmaps && a.compressedPixelFormat == F::NONE) image->generate_mipmaps();
	bytes = image.is_valid() ? int64_t(image->get_data_size()) : 0;
	return image;
}

template <class T>
bool read_vec(const CG::Model& gltf, int32_t accessor, std::vector<T>& out) {
	CG::AccessorView<T> view(gltf, accessor);
	if (view.status() != CG::AccessorViewStatus::Valid) return false;
	out.resize(size_t(view.size()));
	for (int64_t k = 0; k < view.size(); ++k) out[size_t(k)] = view[k];
	return true;
}

class Resources final : public C3::IPrepareRendererResources {
public:
	explicit Resources(std::shared_ptr<Shared> shared) : shared_(std::move(shared)) {}

	CA::Future<C3::TileLoadResultAndRenderResources> prepareInLoadThread(const CA::AsyncSystem& async, C3::TileLoadResult&& result,
	                                                                     const glm::dmat4& transform, const std::any&) override {
		auto* model = std::get_if<CG::Model>(&result.contentKind);
		if (!model) return async.createResolvedFuture(C3::TileLoadResultAndRenderResources{std::move(result), nullptr});
		auto* out = new LoadResult();
		glm::dmat4 root = CesiumGltfContent::GltfUtilities::applyRtcCenter(*model, transform);
		root = CesiumGltfContent::GltfUtilities::applyGltfUpAxisTransform(*model, root);
		model->forEachPrimitiveInScene(-1, [&](CG::Model& gltf, CG::Node&, CG::Mesh&, CG::MeshPrimitive& prim, const glm::dmat4& local) {
			auto pos_it = prim.attributes.find("POSITION");
			if (pos_it == prim.attributes.end() || prim.mode != CG::MeshPrimitive::Mode::TRIANGLES) return;
			std::vector<glm::vec3> pos;
			if (!read_vec(gltf, pos_it->second, pos)) return;
			Surface s;
			s.transform = root * local;
			s.positions.resize(int64_t(pos.size()));
			for (size_t k = 0; k < pos.size(); ++k) s.positions.set(int64_t(k), godot::Vector3(pos[k].x, pos[k].y, pos[k].z));
			if (auto it = prim.attributes.find("NORMAL"); it != prim.attributes.end()) {
				std::vector<glm::vec3> n;
				if (read_vec(gltf, it->second, n) && n.size() == pos.size()) {
					s.normals.resize(int64_t(n.size()));
					for (size_t k = 0; k < n.size(); ++k) s.normals.set(int64_t(k), godot::Vector3(n[k].x, n[k].y, n[k].z));
				}
			}
			if (auto it = prim.attributes.find("COLOR_0"); it != prim.attributes.end()) {
				std::vector<glm::vec4> c4;
				std::vector<glm::vec3> c3;
				if (read_vec(gltf, it->second, c4) && c4.size() == pos.size()) {
					s.colors.resize(int64_t(c4.size()));
					for (size_t k = 0; k < c4.size(); ++k) s.colors.set(int64_t(k), Color(c4[k].x, c4[k].y, c4[k].z, c4[k].w));
				} else if (read_vec(gltf, it->second, c3) && c3.size() == pos.size()) {
					s.colors.resize(int64_t(c3.size()));
					for (size_t k = 0; k < c3.size(); ++k) s.colors.set(int64_t(k), Color(c3[k].x, c3[k].y, c3[k].z, 1.0f));
				}
			}
			// the material: by name (the game's own), or its colour and picture
			const CG::Material* mat = CG::Model::getSafe(&gltf.materials, prim.material);
			std::optional<CG::KhrTextureTransform> uv_transform;
			int32_t uv_set = 0;
			if (mat) {
				s.material_name = mat->name;
				if (mat->pbrMetallicRoughness) {
					const auto& pbr = *mat->pbrMetallicRoughness;
					if (pbr.baseColorFactor.size() >= 4)
						s.base_color = Color(float(pbr.baseColorFactor[0]), float(pbr.baseColorFactor[1]), float(pbr.baseColorFactor[2]), float(pbr.baseColorFactor[3]));
					s.roughness = pbr.roughnessFactor;
					s.metallic = pbr.metallicFactor;
					if (pbr.baseColorTexture) {
						uv_set = int32_t(pbr.baseColorTexture->texCoord);
						if (const auto* tt = pbr.baseColorTexture->getExtension<CG::ExtensionKhrTextureTransform>()) {
							uv_transform = CG::KhrTextureTransform(*tt);
							if (tt->texCoord) uv_set = int32_t(*tt->texCoord);
						}
						if (const CG::Texture* tex = CG::Model::getSafe(&gltf.textures, pbr.baseColorTexture->index)) {
							int32_t source = tex->source;
							if (const auto* basisu = tex->getExtension<CG::ExtensionKhrTextureBasisu>()) source = basisu->source;
							const CG::Image* img = CG::Model::getSafe(&gltf.images, source);
							if (img && img->pAsset) s.picture = Picture{img->pAsset, true};
						}
					}
				}
			}
			if (auto it = prim.attributes.find("TEXCOORD_1"); it != prim.attributes.end() && uv_set != 1) {
				std::vector<glm::vec2> uv2;
				if (read_vec(gltf, it->second, uv2) && uv2.size() == pos.size()) {
					s.uv2s.resize(int64_t(uv2.size()));
					for (size_t k = 0; k < uv2.size(); ++k) s.uv2s.set(int64_t(k), godot::Vector2(uv2[k].x, uv2[k].y));
				}
			}
			if (auto it = prim.attributes.find("TEXCOORD_" + std::to_string(uv_set)); it != prim.attributes.end()) {
				std::vector<glm::vec2> uv;
				if (read_vec(gltf, it->second, uv) && uv.size() == pos.size()) {
					s.uvs.resize(int64_t(uv.size()));
					for (size_t k = 0; k < uv.size(); ++k) {
						glm::dvec2 t = uv_transform ? uv_transform->applyTransform(uv[k].x, uv[k].y) : glm::dvec2(uv[k]);
						s.uvs.set(int64_t(k), godot::Vector2(real_t(t.x), real_t(t.y)));
					}
				}
			}
			const CG::Accessor* ia = CG::Model::getSafe(&gltf.accessors, prim.indices);
			if (ia) {
				auto copy = [&](auto view) {
					s.indices.resize(view.size());
					for (int64_t k = 0; k + 2 < view.size(); k += 3) {             // glTF is counter-clockwise front; Godot clockwise
						s.indices.set(k, int32_t(view[k]));
						s.indices.set(k + 1, int32_t(view[k + 2]));
						s.indices.set(k + 2, int32_t(view[k + 1]));
					}
				};
				if (ia->componentType == CG::Accessor::ComponentType::UNSIGNED_SHORT) copy(CG::AccessorView<uint16_t>(gltf, *ia));
				else if (ia->componentType == CG::Accessor::ComponentType::UNSIGNED_INT) copy(CG::AccessorView<uint32_t>(gltf, *ia));
				else if (ia->componentType == CG::Accessor::ComponentType::UNSIGNED_BYTE) copy(CG::AccessorView<uint8_t>(gltf, *ia));
			}
			if (s.indices.size() >= 300) add_lods(s);
			out->bytes += s.positions.size() * 12 + s.normals.size() * 12 + s.uvs.size() * 8 + s.colors.size() * 16 + s.indices.size() * 4 + s.lod_indices;
			out->surfaces.push_back(std::move(s));
		});
		return async.createResolvedFuture(C3::TileLoadResultAndRenderResources{std::move(result), out});
	}

	RID material_for(Surface& s, Drawn& drawn) {
		Shared& sh = *shared_;
		if (!s.material_name.empty() && sh.by_name.has(String(s.material_name.c_str()))) {
			Ref<Material> m = sh.by_name[String(s.material_name.c_str())];
			if (m.is_valid()) return m->get_rid();
		}
		if (s.picture && s.picture->asset) {
			const CesiumImage::ImageAsset* key = s.picture->asset.get();
			TextureUse& use = sh.textures[key];
			if (use.texture.is_null()) {
				int64_t bytes = 0;
				Ref<Image> image = image_of(*s.picture->asset, bytes);
				if (image.is_valid()) {
					use.texture = ImageTexture::create_from_image(image);
					use.asset = s.picture->asset;
					use.bytes = bytes;
					sh.texture_bytes += bytes;
					Ref<StandardMaterial3D> m;
					m.instantiate();
					m->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, use.texture);
					m->set_albedo(s.base_color);
					m->set_roughness(float(s.roughness));
					m->set_metallic(float(s.metallic));
					m->set_flag(BaseMaterial3D::FLAG_USE_TEXTURE_REPEAT, false);
					if (!s.colors.is_empty()) m->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
					use.material = m;
				}
			}
			if (use.material.is_valid()) {
				use.users += 1;
				drawn.pictures.push_back(key);
				return use.material->get_rid();
			}
		}
		if (sh.fallback.is_valid()) return sh.fallback->get_rid();
		auto key = std::make_tuple(s.base_color.r, s.base_color.g, s.base_color.b, float(s.colors.is_empty() ? 0.0 : 1.0), s.roughness);
		Ref<StandardMaterial3D>& m = sh.plain[key];
		if (m.is_null()) {
			m.instantiate();
			m->set_albedo(s.base_color);
			m->set_roughness(float(s.roughness));
			m->set_metallic(float(s.metallic));
			if (!s.colors.is_empty()) m->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
		}
		return m->get_rid();
	}

	void* prepareInMainThread(C3::Tile&, void* load) override {
		uint64_t t0 = usec();
		auto* in = static_cast<LoadResult*>(load);
		if (!in) return nullptr;
		RenderingServer* rs = RenderingServer::get_singleton();
		auto* drawn = new Drawn();
		for (Surface& s : in->surfaces) {
			drawn->triangles += (s.indices.is_empty() ? s.positions.size() : s.indices.size()) / 3;
			Array arrays;
			arrays.resize(RenderingServer::ARRAY_MAX);
			arrays[RenderingServer::ARRAY_VERTEX] = s.positions;
			if (!s.normals.is_empty()) arrays[RenderingServer::ARRAY_NORMAL] = s.normals;
			if (!s.uvs.is_empty()) arrays[RenderingServer::ARRAY_TEX_UV] = s.uvs;
			if (!s.uv2s.is_empty()) arrays[RenderingServer::ARRAY_TEX_UV2] = s.uv2s;
			if (!s.colors.is_empty()) arrays[RenderingServer::ARRAY_COLOR] = s.colors;
			if (!s.indices.is_empty()) arrays[RenderingServer::ARRAY_INDEX] = s.indices;
			RID mesh = rs->mesh_create();
			rs->mesh_add_surface_from_arrays(mesh, RenderingServer::PRIMITIVE_TRIANGLES, arrays, Array(), s.lods);
			rs->mesh_surface_set_material(mesh, 0, material_for(s, *drawn));
			RID inst = rs->instance_create2(mesh, shared_->scenario);
			rs->instance_set_layer_mask(inst, shared_->layers);
			rs->instance_set_visible(inst, false);
			rs->instance_set_transform(inst, placed(*shared_, s.transform));
			RID shadow_mesh, shadow_inst;                    // (none now: the shadow pass takes the same levels of detail)
			drawn->meshes.push_back(mesh);
			drawn->instances.push_back(inst);
			drawn->shadow_meshes.push_back(shadow_mesh);
			drawn->shadow_instances.push_back(shadow_inst);
			shadows_of(*shared_, *drawn, drawn->instances.size() - 1);
			drawn->transforms.push_back(s.transform);
			drawn->names.push_back(s.material_name);
		}
		drawn->bytes = in->bytes;
		shared_->mesh_bytes += in->bytes;
		shared_->loaded += 1;
		shared_->made_total += 1;
		delete in;
		shared_->main_thread_ms += double(usec() - t0) / 1000.0;
		return drawn;
	}

	void free(C3::Tile&, void* load, void* main) noexcept override {
		delete static_cast<LoadResult*>(load);
		auto* drawn = static_cast<Drawn*>(main);
		if (!drawn) return;
		RenderingServer* rs = RenderingServer::get_singleton();
		for (RID r : drawn->instances) rs->free_rid(r);
		for (RID r : drawn->meshes) rs->free_rid(r);
		for (RID r : drawn->shadow_instances) if (r.is_valid()) rs->free_rid(r);
		for (RID r : drawn->shadow_meshes) if (r.is_valid()) rs->free_rid(r);
		for (const auto* key : drawn->pictures) {
			auto it = shared_->textures.find(key);
			if (it != shared_->textures.end() && --it->second.users <= 0) {
				shared_->texture_bytes -= it->second.bytes;
				shared_->textures.erase(it);
			}
		}
		shared_->mesh_bytes -= drawn->bytes;
		shared_->loaded -= 1;
		shared_->freed_total += 1;
		delete drawn;
	}

	void attachRasterInMainThread(const C3::Tile&, int32_t, const CesiumRasterOverlays::RasterOverlayTile&, void*, const glm::dvec2&, const glm::dvec2&) override {}
	void detachRasterInMainThread(const C3::Tile&, int32_t, const CesiumRasterOverlays::RasterOverlayTile&, void*) noexcept override {}
	void* prepareRasterInLoadThread(CesiumImage::ImageAsset&, const std::any&) override { return nullptr; }
	void* prepareRasterInMainThread(CesiumRasterOverlays::RasterOverlayTile&, void*) override { return nullptr; }
	void freeRaster(const CesiumRasterOverlays::RasterOverlayTile&, void*, void*) noexcept override {}

private:
	std::shared_ptr<Shared> shared_;
};

void shadows_of(const Shared& s, const Drawn& d, size_t k) {
	RenderingServer* rs = RenderingServer::get_singleton();
	const bool coarse = s.cast_shadows && s.cheap_shadows && k < d.shadow_instances.size() && d.shadow_instances[k].is_valid();
	rs->instance_geometry_set_cast_shadows_setting(d.instances[k], s.cast_shadows && !coarse ? RenderingServer::SHADOW_CASTING_SETTING_ON : RenderingServer::SHADOW_CASTING_SETTING_OFF);
	if (k < d.shadow_instances.size() && d.shadow_instances[k].is_valid())
		rs->instance_geometry_set_cast_shadows_setting(d.shadow_instances[k], coarse ? RenderingServer::SHADOW_CASTING_SETTING_SHADOWS_ONLY : RenderingServer::SHADOW_CASTING_SETTING_OFF);
}

// shown or hidden, with its shadow copy
void show_drawn(Drawn& d, bool on) {
	RenderingServer* rs = RenderingServer::get_singleton();
	for (RID r : d.instances) rs->instance_set_visible(r, on);
	for (RID r : d.shadow_instances) if (r.is_valid()) rs->instance_set_visible(r, on);
}

Drawn* drawn_of(const C3::Tile& tile) {
	// (only a finished tile holds a Drawn: cesium-native walks every tile not Unloaded, and one in
	// ContentLoaded still holds the workers' LoadResult until its main-thread part runs; read as a
	// Drawn it crashed set_cast_shadows and the other walks: native_machine_test_real_test)
	if (tile.getState() != C3::TileLoadState::Done) return nullptr;
	const C3::TileRenderContent* content = tile.getContent().getRenderContent();
	return content ? static_cast<Drawn*>(content->getRenderResources()) : nullptr;
}

}  // namespace

// ---- the node -----------------------------------------------------------------------------------
class CommandTiles3D : public Node3D {
	GDCLASS(CommandTiles3D, Node3D)

public:
	~CommandTiles3D() override { close(); }

	void set_tileset_path(const String& p) { path_ = p; }
	String get_tileset_path() const { return path_; }
	void set_planet_radius(double r) { radius_ = r; }
	double get_planet_radius() const { return radius_; }
	void set_maximum_screen_space_error(double v) { sse_ = v; if (tileset_) tileset_->getOptions().maximumScreenSpaceError = v; }
	double get_maximum_screen_space_error() const { return sse_; }
	void set_maximum_cached_mb(int v) { cache_mb_ = v; if (tileset_) tileset_->getOptions().maximumCachedBytes = int64_t(v) * 1024 * 1024; }
	int get_maximum_cached_mb() const { return cache_mb_; }
	void set_material(const Ref<Material>& m) { material_ = m; if (shared_) shared_->fallback = m; }
	Ref<Material> get_material() const { return material_; }
	void set_materials(const Dictionary& d) {
		materials_ = d;
		if (!shared_) return;
		shared_->by_name = d;
		if (!tileset_) return;
		RenderingServer* rs = RenderingServer::get_singleton();
		tileset_->forEachLoadedTile([&](const C3::Tile& t) {          // (what is loaded takes the new ones too)
			Drawn* drawn = drawn_of(t);
			if (!drawn) return;
			for (size_t k = 0; k < drawn->meshes.size() && k < drawn->names.size(); ++k) {
				const String name(drawn->names[k].c_str());
				if (!d.has(name)) continue;
				Ref<Material> m = d[name];
				if (!m.is_valid()) continue;
				rs->mesh_surface_set_material(drawn->meshes[k], 0, m->get_rid());
				if (k < drawn->shadow_meshes.size() && drawn->shadow_meshes[k].is_valid()) rs->mesh_surface_set_material(drawn->shadow_meshes[k], 0, m->get_rid());
			}
		});
	}
	Dictionary get_materials() const { return materials_; }
	// the tiles' shadows (the world view's "ground casts shadows"); cheap: cast by a coarser copy
	void set_cast_shadows(bool v) { cast_shadows_ = v; apply_shadows(); }
	bool get_cast_shadows() const { return cast_shadows_; }
	void set_cheap_shadows(bool v) { cheap_shadows_ = v; apply_shadows(); }
	bool get_cheap_shadows() const { return cheap_shadows_; }
	void apply_shadows() {
		if (!shared_) return;
		shared_->cast_shadows = cast_shadows_;
		shared_->cheap_shadows = cheap_shadows_;
		if (!tileset_) return;
		tileset_->forEachLoadedTile([&](const C3::Tile& t) {
			if (Drawn* d = drawn_of(t))
				for (size_t k = 0; k < d->instances.size(); ++k) shadows_of(*shared_, *d, k);
		});
	}

	// Other cameras whose views choose tiles too (R-0390: the rings of foundation/sun_cache_v1.gd,
	// which draw what never moves into kept shadow pictures around the focus). One choice for all
	// the views (cesium-native refines a tile where any of them needs it), so the tiles never lie
	// over each other; what only a ring needs lies outside the player's view and is culled there.
	// They count at EXTRA_VIEW_SHARE of their pixels: a ring's depth needs less than the screen.
	static constexpr double EXTRA_VIEW_SHARE = 0.25;
	void set_view_cameras(const Array& cameras) {
		view_cameras_.clear();
		for (int64_t k = 0; k < cameras.size(); ++k)
			if (Camera3D* c = Object::cast_to<Camera3D>(cameras[k].operator Object*())) view_cameras_.push_back(ObjectID(c->get_instance_id()));
	}
	Array get_view_cameras() const {
		Array out;
		for (ObjectID id : view_cameras_)
			if (Object* o = ObjectDB::get_instance(id)) out.push_back(o);
		return out;
	}
	// the render layers of every tile: with a sun cache attached, its KEPT layer too, so its rings
	// draw the ground (sun_cache_v1.gd keep(); the sun then leaves KEPT out of its own shadows)
	void set_layers(int64_t v) {
		layers_ = uint32_t(v);
		if (shared_) shared_->layers = layers_;
		if (!tileset_) return;
		RenderingServer* rs = RenderingServer::get_singleton();
		tileset_->forEachLoadedTile([&](const C3::Tile& t) {
			if (Drawn* d = drawn_of(t))
				for (RID r : d->instances) rs->instance_set_layer_mask(r, layers_);
		});
	}
	int64_t get_layers() const { return layers_; }

	// Use the camera's actual projection for overhead maps, shifted frusta and either aspect lock.
	void add_view(std::vector<C3::ViewState>& views, Camera3D* camera, double share) {
		const godot::Vector2 px = camera->get_viewport()->get_visible_rect().size;
		if (px.x <= 0 || px.y <= 0) return;
		const Transform3D local = get_global_transform().affine_inverse() * camera->get_camera_transform();
		const godot::Vector3 f = -local.basis.get_column(2).normalized(), u = local.basis.get_column(1).normalized();
		const glm::dvec3 eye = origin_ + glm::dvec3(local.origin.x, local.origin.y, local.origin.z);
		if (views.empty()) last_eye_ = godot::Vector3(real_t(eye.x), real_t(eye.y), real_t(eye.z));
		const auto view = CesiumGeometry::Transforms::createViewMatrix(eye, glm::dvec3(f.x, f.y, f.z), glm::dvec3(u.x, u.y, u.z));
		const godot::Projection lens = camera->get_camera_projection();
		glm::dmat4 projection;
		// Godot's camera returns Y up and depth [-1, 1]. Cesium measures error with
		// Y down and culls in reverse depth [1, 0]. Convert before the perspective divide.
		for (int col = 0; col < 4; ++col) {
			const auto& v = lens[col];
			projection[col] = glm::dvec4(v.x, -v.y, (double(v.w) - v.z) * 0.5, v.w);
		}
		views.emplace_back(view, projection, glm::dvec2(px.x, px.y) * share, CesiumGeospatial::Ellipsoid(radius_, radius_, radius_));
	}

	void set_procedural(bool v) { procedural_ = v; }
	bool get_procedural() const { return procedural_; }
	void set_noise(const Ref<Noise>& n) { noise_ = n; }
	Ref<Noise> get_noise() const { return noise_; }
	void set_amplitude(double v) { amplitude_ = v; }
	double get_amplitude() const { return amplitude_; }
	void set_feature_size(double v) { feature_ = v; }
	double get_feature_size() const { return feature_; }
	void set_max_level(int v) { max_level_ = v; }
	int get_max_level() const { return max_level_; }
	// a planet bundle's folder (tools/mapbundle): its own tiles drawn, no tileset.json needed
	void set_bundle_path(const String& p) { bundle_path_ = p; }
	String get_bundle_path() const { return bundle_path_; }
	void set_use_detail(bool v) { use_detail_ = v; }
	bool get_use_detail() const { return use_detail_; }
	// a face's (cells + 1)^2 heights above the radius (Bundle.layer("height", face)): finer tiles
	// the bundle does not ship are made from them
	// a flat map's corner heights, (width + 1) x (height + 1), rows z, and its square's size: its
	// ground drawn as a quadtree of tiles (material flat_ground), no file needed
	void set_flat_heights(int width, int height, const PackedFloat32Array& heights, double square, bool studio_land) {
		studio_land_ = studio_land;
		flat_w_ = width;
		flat_h_ = height;
		flat_square_ = square;
		flat_heights_.assign(heights.ptr(), heights.ptr() + heights.size());
	}

	void set_face_heights(int face, const PackedFloat32Array& heights) {
		std::vector<float> h(heights.ptr(), heights.ptr() + heights.size());
		if (bundle_) bundle_->set_face(face, h);
		pending_faces_[face] = std::move(h);
	}

	// the world point drawn at this node's origin (double); the camera is read relative to it
	void set_origin(double x, double y, double z) { origin_ = glm::dvec3(x, y, z); if (shared_) shared_->origin = origin_; }
	PackedFloat64Array get_origin() const { PackedFloat64Array a; a.push_back(origin_.x); a.push_back(origin_.y); a.push_back(origin_.z); return a; }

	// the procedural planet's height at a unit direction (what is drawn there)
	double procedural_height(const godot::Vector3& dir) const {
		PlanetSpec spec = spec_of();
		ProceduralPlanet p(spec);
		return p.height(glm::normalize(glm::dvec3(dir.x, dir.y, dir.z)));
	}

	String open() {
		close();
		if (!procedural_ && path_.is_empty() && bundle_path_.is_empty() && flat_heights_.empty()) return "no tileset_path";
		if (!is_inside_tree()) return "not in the tree";
		shared_ = std::make_shared<Shared>();
		shared_->scenario = get_world_3d()->get_scenario();
		shared_->fallback = material_;
		shared_->by_name = materials_;
		shared_->node_to_world = get_global_transform();
		shared_->origin = origin_;
		shared_->cast_shadows = cast_shadows_;
		shared_->cheap_shadows = cheap_shadows_;
		shared_->layers = layers_;
		// half the cores for loading tiles (2 on a Raspberry Pi 4/5, 6 at most): the simulation,
		// Godot's renderer and its own worker pool keep the rest (ground_ab_v1.gd: on a loaded
		// machine three threads took 1.5 to 3.7 s to settle a map while the main thread spent 55 ms)
		workers_ = std::make_shared<Workers>(std::clamp(int(std::thread::hardware_concurrency()) / 2, 2, 6));
		patches_ = std::make_shared<HeightPatches>();
		C3::TilesetExternals externals{std::make_shared<Files>(), std::make_shared<Resources>(shared_), CA::AsyncSystem(workers_),
		                               std::make_shared<CesiumUtility::CreditSystem>()};
		externals.pGltfModifier = patches_;
		async_ = std::make_unique<CA::AsyncSystem>(externals.asyncSystem);
		C3::TilesetOptions options;
		options.maximumScreenSpaceError = sse_;
		options.maximumCachedBytes = int64_t(cache_mb_) * 1024 * 1024;
		options.enableFogCulling = false;                   // fog density is by height above Earth's ellipsoid
		options.enableOcclusionCulling = false;             // no occlusion proxies drawn here
		options.ellipsoid = CesiumGeospatial::Ellipsoid(radius_, radius_, radius_);
		// what this GPU and renderer take (Godot's own answer): BC7/BC3/BC1 on desktop GPUs, ASTC on
		// Apple's, ETC2 on the Raspberry Pi; cesium-native transcodes Basis pictures to the best of them
		RenderingServer* features = RenderingServer::get_singleton();
		CesiumImage::SupportedGpuCompressedPixelFormats gpu;
		gpu.ASTC_4x4_RGBA = features->has_os_feature("astc");
		gpu.BC7_RGBA = features->has_os_feature("bptc");
		gpu.BC3_RGBA = gpu.BC1_RGB = features->has_os_feature("s3tc");
		gpu.ETC2_RGBA = features->has_os_feature("etc2");
		gpu.ETC1_RGB = features->has_os_feature("etc");
		options.contentOptions.ktx2TranscodeTargets = CesiumImage::Ktx2TranscodeTargets(gpu, false);
		if (procedural_) {
			tileset_ = ProceduralPlanet::create(externals, options, spec_of());
		} else if (!flat_heights_.empty()) {
			if (flat_w_ < 2 || flat_h_ < 2 || flat_heights_.size() != size_t(flat_w_) * size_t(flat_h_)) { close(); return "flat heights do not match their size"; }
			tileset_ = FlatGround::create(externals, options, std::make_unique<FlatGround>(flat_w_, flat_h_, flat_square_, flat_heights_, studio_land_));
		} else if (!bundle_path_.is_empty()) {
			std::string error;
			auto loader = PlanetBundle::read(std::string(bundle_path_.utf8().get_data()), use_detail_, error);
			if (!loader) { close(); return String(error.c_str()); }
			for (auto& [face, h] : pending_faces_) loader->set_face(face, h);
			bundle_ = loader.get();
			tileset_ = PlanetBundle::create(externals, options, std::move(loader));
		} else {
			std::string url = "file://" + std::string(path_.utf8().get_data());
			tileset_ = std::make_unique<C3::Tileset>(externals, url, options);
		}
		set_process(true);
		return "";
	}

	void close() {
		set_process(false);
		if (!tileset_) return;
		hide_all();
		shown_.clear();
		shown_tiles_.clear();                               // (the tiles go with the tileset)
		// a tileset closed while its tileset.json is still being read: let that finish first
		// (otherwise its continuation ran after the tileset was gone, and Godot crashed on exit)
		auto& root = tileset_->getRootTileAvailableEvent();
		for (int k = 0; k < 5000 && !root.isReady(); ++k) {
			async_->dispatchMainThreadTasks();
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		bundle_ = nullptr;
		// tiles still loading keep cesium-native's content manager, and through it this node's
		// materials, until their work ends on the main thread: run that before the workers stop
		// (otherwise the ground material and its pictures were left at exit: campaign_real_test)
		CA::SharedFuture<void> gone = tileset_->getAsyncDestructionCompleteEvent();
		tileset_.reset();                                   // frees every tile's resources
		for (int k = 0; k < 5000 && !gone.isReady(); ++k) {
			async_->dispatchMainThreadTasks();
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		if (!gone.isReady()) UtilityFunctions::push_warning("CommandTiles3D: tiles still loading 5 s after closing");
		async_->dispatchMainThreadTasks();
		workers_.reset();                                   // runs what is left, then joins
		async_.reset();
		patches_.reset();
	}

	// a changed tile ("face_level_x_y"): its 33 x 33 heights above the radius and normals, as
	// BarPlanetSim.tile_heights gives them (normals empty: made from the new shape), and how far the
	// ground moved at most (the skirt goes that much deeper); drawn again by apply_tile_heights()
	bool set_tile_heights(const String& name, const PackedFloat32Array& heights, const PackedVector3Array& normals, double deeper = 0.0) {
		if (!patches_ || heights.size() != 33 * 33) return false;
		HeightPatches::Patch p;
		p.deeper = deeper;
		p.heights.assign(heights.ptr(), heights.ptr() + heights.size());
		for (int64_t k = 0; k < normals.size(); ++k) p.normals.emplace_back(normals[k].x, normals[k].y, normals[k].z);
		patches_->put(std::string(name.utf8().get_data()), std::move(p));
		return true;
	}
	void apply_tile_heights() { if (patches_) patches_->trigger(); }
	void clear_tile_heights() { if (patches_) { patches_->forget_all(); patches_->trigger(); } }

	Dictionary get_stats() const {
		Dictionary d;
		d["shown"] = int(shown_.size());
		d["loaded"] = shared_ ? shared_->loaded : 0;
		d["mesh_bytes"] = shared_ ? int64_t(shared_->mesh_bytes.load()) : int64_t(0);
		d["gpu_bytes"] = d["mesh_bytes"];
		d["texture_bytes"] = shared_ ? shared_->texture_bytes : int64_t(0);
		d["textures"] = shared_ ? int(shared_->textures.size()) : 0;
		d["update_ms"] = last_update_ms_;
		d["main_thread_ms"] = last_main_ms_;
		d["worst_frame_ms"] = worst_frame_ms_;
		d["loading"] = loading_;
		int waiting = 0;                                   // (loaded by the workers, not drawn yet)
		if (tileset_)
			tileset_->forEachLoadedTile([&](const C3::Tile& t) { waiting += t.getState() == C3::TileLoadState::ContentLoaded; });
		d["waiting"] = waiting;
		d["frames"] = frames_;
		d["visited"] = visited_;
		d["culled"] = culled_;
		d["depth"] = depth_;
		d["made_total"] = shared_ ? shared_->made_total : int64_t(0);
		d["freed_total"] = shared_ ? shared_->freed_total : int64_t(0);
		d["patches"] = patches_ ? int(patches_->count()) : 0;
		d["made_from_heights"] = bundle_ ? int64_t(bundle_->made_from_heights.load()) : int64_t(0);
		d["rebuilt"] = patches_ ? int64_t(patches_->rebuilt.load()) : int64_t(0);
		PackedStringArray names;
		if (patches_)
			for (const auto& n : patches_->rebuilt_names()) names.push_back(String(n.c_str()));
		d["rebuilt_names"] = names;
		d["eye"] = last_eye_;
		d["shown_ids"] = shown_ids();
		int64_t triangles = 0;
		PackedVector3Array centers;
		for (const C3::Tile* t : shown_tiles_) {
			if (Drawn* drawn = drawn_of(*t)) triangles += drawn->triangles;
			glm::dvec3 c = Cesium3DTiles::getBoundingVolumeCenter(t->getBoundingVolume());
			centers.push_back(godot::Vector3(real_t(c.x), real_t(c.y), real_t(c.z)));
		}
		d["shown_centers"] = centers;
		d["triangles"] = triangles; // selected meshes, before renderer LOD
		return d;
	}

	// tile ids on show: content URIs for tileset.json tiles ("tiles/0_1_0_1.glb"), S2 cell ids (decimal) procedurally
	PackedStringArray shown_ids() const {
		PackedStringArray out;
		for (const C3::Tile* t : shown_tiles_) {
			const auto* id = std::get_if<std::string>(&t->getTileID());
			if (id) out.push_back(String(id->c_str()));
		}
		return out;
	}

	void reset_worst() { worst_frame_ms_ = 0.0; }

	// a loaded tile (its id as shown_ids gives it): its first mesh, read back by a test
	RID tile_mesh(const String& id) {
		const std::string want(id.utf8().get_data());
		RID found;
		if (tileset_)
			tileset_->forEachLoadedTile([&](const C3::Tile& t) {
				const auto* tid = std::get_if<std::string>(&t.getTileID());
				if (found.is_valid() || !tid || *tid != want) return;
				if (Drawn* d = drawn_of(t))
					if (!d->meshes.empty()) found = d->meshes[0];
			});
		return found;
	}

	// the ids of every tile loaded with something to draw (on show or not)
	PackedStringArray loaded_ids() {
		PackedStringArray out;
		if (tileset_)
			tileset_->forEachLoadedTile([&](const C3::Tile& t) {
				const auto* tid = std::get_if<std::string>(&t.getTileID());
				if (tid && drawn_of(t)) out.push_back(String(tid->c_str()));
			});
		return out;
	}

	void _process(double delta) override {
		if (refreshed_) { refreshed_ = false; return; }    // (update_now ran this frame)
		refresh(delta);
	}

	// the camera's view now, not at the next frame (a game that asks what is drawn right after
	// moving the camera, as command_planet_view_v1.gd's update_view does)
	void update_now() {
		refresh(0.0);
		refreshed_ = true;
	}

	// let the loads under way land for up to ms (their main-thread work runs; no tiles are chosen,
	// so what has loaded waits to be drawn until the next update): for a test
	void settle(int ms) {
		if (!tileset_) return;
		const uint64_t until = usec() + uint64_t(std::max(0, ms)) * 1000;
		while (usec() < until) {
			async_->dispatchMainThreadTasks();
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		}
		async_->dispatchMainThreadTasks();
	}

	// the coarsest tiles of every side, loaded before anything is shown (as our own planet view
	// makes its base before drawing): views from six sides, until nothing is loading
	bool load_base(int timeout_ms) {
		if (!tileset_) return false;
		const double away = radius_ * 4.0;                // (not "far": a macro in Windows' headers)
		std::vector<C3::ViewState> views;
		const glm::dvec3 axes[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
		for (const auto& a : axes) {
			const glm::dvec3 up = std::abs(a.y) > 0.5 ? glm::dvec3(0, 0, 1) : glm::dvec3(0, 1, 0);
			views.emplace_back(a * away, -a, up, glm::dvec2(1024.0, 1024.0), 1.2, 1.2, CesiumGeospatial::Ellipsoid(radius_, radius_, radius_));
		}
		const uint64_t until = usec() + uint64_t(timeout_ms) * 1000;
		while (usec() < until) {
			async_->dispatchMainThreadTasks();
			const C3::ViewUpdateResult& r = tileset_->updateViewGroup(tileset_->getDefaultViewGroup(), views, 0.0f);
			tileset_->loadTiles();
			bool all = !r.tilesToRenderThisFrame.empty() && r.workerThreadTileLoadQueueLength + r.mainThreadTileLoadQueueLength == 0;
			for (const auto& t : r.tilesToRenderThisFrame) all = all && drawn_of(*t) != nullptr;
			if (all) return true;
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		}
		return false;
	}

	void refresh(double delta) {
		if (!tileset_ || !is_visible_in_tree()) return;
		uint64_t t0 = usec();
		double main_before = shared_->main_thread_ms;
		async_->dispatchMainThreadTasks();
		shared_->node_to_world = get_global_transform();
		shared_->origin = origin_;
		Camera3D* cam = get_viewport() ? get_viewport()->get_camera_3d() : nullptr;
		if (cam) {
			std::vector<C3::ViewState> views;
			add_view(views, cam, 1.0);
			for (ObjectID id : view_cameras_) {
				auto* extra = Object::cast_to<Camera3D>(ObjectDB::get_instance(id));
				if (extra && extra->is_inside_tree() && extra->get_viewport()) add_view(views, extra, EXTRA_VIEW_SHARE);
			}
			if (views.empty()) return;
			const C3::ViewUpdateResult& result = tileset_->updateViewGroup(tileset_->getDefaultViewGroup(), views, float(delta));
			tileset_->loadTiles();
			loading_ = int(result.workerThreadTileLoadQueueLength + result.mainThreadTileLoadQueueLength);
			visited_ = int(result.tilesVisited);
			culled_ = int(result.tilesCulled);
			depth_ = int(result.maxDepthVisited);
			std::unordered_set<const C3::Tile*> now;
			for (const auto& t : result.tilesToRenderThisFrame) now.insert(t.get());
			RenderingServer* rs = RenderingServer::get_singleton();
			for (const C3::Tile* t : shown_tiles_)
				if (!now.count(t))
					if (Drawn* d = drawn_of(*t)) show_drawn(*d, false);
			// where the tiles are put changes only with the node or the origin: tiles shown last frame
			// as well are left alone then (no rendering-server calls per tile per frame)
			const bool moved = shared_->node_to_world != placed_world_ || origin_ != placed_origin_;
			placed_world_ = shared_->node_to_world;
			placed_origin_ = origin_;
			const std::unordered_set<const C3::Tile*> before = std::move(shown_);
			shown_.clear();
			shown_tiles_.clear();
			for (const C3::Tile* t : now) {
				Drawn* d = drawn_of(*t);
				if (!d) continue;
				if (!moved && before.count(t) && d->placed) {
					shown_.insert(t);
					shown_tiles_.push_back(t);
					continue;
				}
				d->placed = true;
				for (size_t k = 0; k < d->instances.size(); ++k) {
					const Transform3D at = placed(*shared_, d->transforms[k]);
					rs->instance_set_transform(d->instances[k], at);
					if (k < d->shadow_instances.size() && d->shadow_instances[k].is_valid()) rs->instance_set_transform(d->shadow_instances[k], at);
				}
				show_drawn(*d, true);
				shown_.insert(t);
				shown_tiles_.push_back(t);
			}
		}
		last_main_ms_ = shared_->main_thread_ms - main_before;
		last_update_ms_ = double(usec() - t0) / 1000.0;
		worst_frame_ms_ = std::max(worst_frame_ms_, last_update_ms_);
		frames_ += 1;
	}

	void _notification(int what) {
		if (what == NOTIFICATION_VISIBILITY_CHANGED && tileset_ && !is_visible_in_tree()) {
			hide_all();
		}
		if (what == NOTIFICATION_EXIT_TREE) close();
	}

protected:
	static void _bind_methods() {
		ClassDB::bind_method(D_METHOD("set_tileset_path", "path"), &CommandTiles3D::set_tileset_path);
		ClassDB::bind_method(D_METHOD("get_tileset_path"), &CommandTiles3D::get_tileset_path);
		ClassDB::bind_method(D_METHOD("set_planet_radius", "radius"), &CommandTiles3D::set_planet_radius);
		ClassDB::bind_method(D_METHOD("get_planet_radius"), &CommandTiles3D::get_planet_radius);
		ClassDB::bind_method(D_METHOD("set_maximum_screen_space_error", "pixels"), &CommandTiles3D::set_maximum_screen_space_error);
		ClassDB::bind_method(D_METHOD("get_maximum_screen_space_error"), &CommandTiles3D::get_maximum_screen_space_error);
		ClassDB::bind_method(D_METHOD("set_maximum_cached_mb", "mb"), &CommandTiles3D::set_maximum_cached_mb);
		ClassDB::bind_method(D_METHOD("get_maximum_cached_mb"), &CommandTiles3D::get_maximum_cached_mb);
		ClassDB::bind_method(D_METHOD("set_material", "material"), &CommandTiles3D::set_material);
		ClassDB::bind_method(D_METHOD("get_material"), &CommandTiles3D::get_material);
		ClassDB::bind_method(D_METHOD("set_materials", "materials"), &CommandTiles3D::set_materials);
		ClassDB::bind_method(D_METHOD("get_materials"), &CommandTiles3D::get_materials);
		ClassDB::bind_method(D_METHOD("set_cast_shadows", "on"), &CommandTiles3D::set_cast_shadows);
		ClassDB::bind_method(D_METHOD("set_view_cameras", "cameras"), &CommandTiles3D::set_view_cameras);
		ClassDB::bind_method(D_METHOD("get_view_cameras"), &CommandTiles3D::get_view_cameras);
		ClassDB::bind_method(D_METHOD("set_layers", "mask"), &CommandTiles3D::set_layers);
		ClassDB::bind_method(D_METHOD("get_layers"), &CommandTiles3D::get_layers);
		ClassDB::bind_method(D_METHOD("get_cast_shadows"), &CommandTiles3D::get_cast_shadows);
		ClassDB::bind_method(D_METHOD("set_cheap_shadows", "on"), &CommandTiles3D::set_cheap_shadows);
		ClassDB::bind_method(D_METHOD("get_cheap_shadows"), &CommandTiles3D::get_cheap_shadows);
		ClassDB::bind_method(D_METHOD("set_procedural", "on"), &CommandTiles3D::set_procedural);
		ClassDB::bind_method(D_METHOD("get_procedural"), &CommandTiles3D::get_procedural);
		ClassDB::bind_method(D_METHOD("set_noise", "noise"), &CommandTiles3D::set_noise);
		ClassDB::bind_method(D_METHOD("get_noise"), &CommandTiles3D::get_noise);
		ClassDB::bind_method(D_METHOD("set_amplitude", "metres"), &CommandTiles3D::set_amplitude);
		ClassDB::bind_method(D_METHOD("get_amplitude"), &CommandTiles3D::get_amplitude);
		ClassDB::bind_method(D_METHOD("set_feature_size", "metres"), &CommandTiles3D::set_feature_size);
		ClassDB::bind_method(D_METHOD("get_feature_size"), &CommandTiles3D::get_feature_size);
		ClassDB::bind_method(D_METHOD("set_max_level", "level"), &CommandTiles3D::set_max_level);
		ClassDB::bind_method(D_METHOD("get_max_level"), &CommandTiles3D::get_max_level);
		ClassDB::bind_method(D_METHOD("set_bundle_path", "folder"), &CommandTiles3D::set_bundle_path);
		ClassDB::bind_method(D_METHOD("get_bundle_path"), &CommandTiles3D::get_bundle_path);
		ClassDB::bind_method(D_METHOD("set_use_detail", "on"), &CommandTiles3D::set_use_detail);
		ClassDB::bind_method(D_METHOD("get_use_detail"), &CommandTiles3D::get_use_detail);
		ClassDB::bind_method(D_METHOD("set_face_heights", "face", "heights"), &CommandTiles3D::set_face_heights);
		ClassDB::bind_method(D_METHOD("set_flat_heights", "width", "height", "heights", "square", "studio_land"), &CommandTiles3D::set_flat_heights, DEFVAL(false));
		ClassDB::bind_method(D_METHOD("set_origin", "x", "y", "z"), &CommandTiles3D::set_origin);
		ClassDB::bind_method(D_METHOD("get_origin"), &CommandTiles3D::get_origin);
		ClassDB::bind_method(D_METHOD("procedural_height", "direction"), &CommandTiles3D::procedural_height);
		ClassDB::bind_method(D_METHOD("open"), &CommandTiles3D::open);
		ClassDB::bind_method(D_METHOD("close"), &CommandTiles3D::close);
		ClassDB::bind_method(D_METHOD("set_tile_heights", "name", "heights", "normals", "deeper"), &CommandTiles3D::set_tile_heights, DEFVAL(0.0));
		ClassDB::bind_method(D_METHOD("apply_tile_heights"), &CommandTiles3D::apply_tile_heights);
		ClassDB::bind_method(D_METHOD("clear_tile_heights"), &CommandTiles3D::clear_tile_heights);
		ClassDB::bind_method(D_METHOD("get_stats"), &CommandTiles3D::get_stats);
		ClassDB::bind_method(D_METHOD("reset_worst"), &CommandTiles3D::reset_worst);
		ClassDB::bind_method(D_METHOD("update_now"), &CommandTiles3D::update_now);
		ClassDB::bind_method(D_METHOD("settle", "ms"), &CommandTiles3D::settle);
		ClassDB::bind_method(D_METHOD("tile_mesh", "id"), &CommandTiles3D::tile_mesh);
		ClassDB::bind_method(D_METHOD("loaded_ids"), &CommandTiles3D::loaded_ids);
		ClassDB::bind_method(D_METHOD("load_base", "timeout_ms"), &CommandTiles3D::load_base);
		ADD_PROPERTY(PropertyInfo(Variant::STRING, "tileset_path"), "set_tileset_path", "get_tileset_path");
		ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "planet_radius"), "set_planet_radius", "get_planet_radius");
		ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "maximum_screen_space_error"), "set_maximum_screen_space_error", "get_maximum_screen_space_error");
		ADD_PROPERTY(PropertyInfo(Variant::INT, "maximum_cached_mb"), "set_maximum_cached_mb", "get_maximum_cached_mb");
		ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "material", PROPERTY_HINT_RESOURCE_TYPE, "Material"), "set_material", "get_material");
		ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "materials"), "set_materials", "get_materials");
		ADD_PROPERTY(PropertyInfo(Variant::BOOL, "cast_shadows"), "set_cast_shadows", "get_cast_shadows");
		ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "view_cameras"), "set_view_cameras", "get_view_cameras");
		ADD_PROPERTY(PropertyInfo(Variant::INT, "layers", PROPERTY_HINT_LAYERS_3D_RENDER), "set_layers", "get_layers");
		ADD_PROPERTY(PropertyInfo(Variant::BOOL, "cheap_shadows"), "set_cheap_shadows", "get_cheap_shadows");
		ADD_PROPERTY(PropertyInfo(Variant::BOOL, "procedural"), "set_procedural", "get_procedural");
		ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "noise", PROPERTY_HINT_RESOURCE_TYPE, "Noise"), "set_noise", "get_noise");
		ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "amplitude"), "set_amplitude", "get_amplitude");
		ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "feature_size"), "set_feature_size", "get_feature_size");
		ADD_PROPERTY(PropertyInfo(Variant::INT, "max_level"), "set_max_level", "get_max_level");
		ADD_PROPERTY(PropertyInfo(Variant::STRING, "bundle_path"), "set_bundle_path", "get_bundle_path");
		ADD_PROPERTY(PropertyInfo(Variant::BOOL, "use_detail"), "set_use_detail", "get_use_detail");
	}

private:
	PlanetSpec spec_of() const {
		PlanetSpec s;
		s.radius = radius_;
		s.amplitude = amplitude_;
		s.feature = feature_;
		s.max_level = max_level_;
		s.noise = noise_;
		return s;
	}

	void hide_all() {
		RenderingServer* rs = RenderingServer::get_singleton();
		for (const C3::Tile* t : shown_tiles_)
			if (Drawn* d = drawn_of(*t)) show_drawn(*d, false);
		(void)rs;
		shown_.clear();                                  // (shown again, and put, by the next refresh)
		shown_tiles_.clear();
	}

	String path_;
	double radius_ = 6378137.0;
	double sse_ = 16.0;
	int cache_mb_ = 512;
	Ref<Material> material_;
	Dictionary materials_;
	bool procedural_ = false;
	bool cast_shadows_ = true, cheap_shadows_ = true;
	std::vector<ObjectID> view_cameras_;
	uint32_t layers_ = 1;
	Ref<Noise> noise_;
	double amplitude_ = 6000.0, feature_ = 400000.0;
	int max_level_ = 21;
	String bundle_path_;
	bool use_detail_ = true;
	std::map<int, std::vector<float>> pending_faces_;
	int flat_w_ = 0, flat_h_ = 0;
	bool studio_land_ = false;
	double flat_square_ = 8.0;
	std::vector<float> flat_heights_;
	PlanetBundle* bundle_ = nullptr;                   // owned by tileset_
	glm::dvec3 origin_{0.0};
	Transform3D placed_world_;                         // (what the shown tiles were last put with)
	glm::dvec3 placed_origin_{0.0};
	std::shared_ptr<Shared> shared_;
	std::shared_ptr<Workers> workers_;
	std::shared_ptr<HeightPatches> patches_;
	std::unique_ptr<CA::AsyncSystem> async_;
	std::unique_ptr<C3::Tileset> tileset_;
	std::unordered_set<const C3::Tile*> shown_;
	std::vector<const C3::Tile*> shown_tiles_;
	double last_update_ms_ = 0.0, last_main_ms_ = 0.0, worst_frame_ms_ = 0.0;
	int loading_ = 0, visited_ = 0, culled_ = 0, depth_ = 0;
	bool refreshed_ = false;
	godot::Vector3 last_eye_;
	int64_t frames_ = 0;
};

void initialize_tiles(ModuleInitializationLevel level) {
	if (level != MODULE_INITIALIZATION_LEVEL_SCENE) return;
	CesiumGltfConverters::registerAllConverterTypes();       // .glb, .b3dm, ... by their first bytes
	GDREGISTER_CLASS(CommandTiles3D);
}

#ifndef COMMAND_STUDIO_CESIUM
void uninitialize_tiles(ModuleInitializationLevel level) {
	if (level != MODULE_INITIALIZATION_LEVEL_SCENE) return;
	// godot-cpp frees its binding to an engine singleton at the core level's end, when Godot has
	// already deleted RenderingServer: a crash on exit in TILES-1's first runs, whenever this
	// library had called RenderingServer::get_singleton(). Forget the singleton here instead
	// (its small wrapper is left to the process's end).
	ClassDB::_unregister_engine_singleton(RenderingServer::get_class_static());
}

extern "C" GDExtensionBool GDE_EXPORT command_tiles3d_init(GDExtensionInterfaceGetProcAddress get_proc, GDExtensionClassLibraryPtr library,
                                                           GDExtensionInitialization* init) {
	GDExtensionBinding::InitObject object(get_proc, library, init);
	object.register_initializer(initialize_tiles);
	object.register_terminator(uninitialize_tiles);
	object.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_SCENE);
	return object.init();
}
#endif
