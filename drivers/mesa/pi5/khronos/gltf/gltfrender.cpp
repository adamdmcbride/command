// gltfrender: headless glTF 2.0 renderer on Google Filament (gltfio, PBR + KHR material extensions), for the
// Pi 5 / MacBook Khronos lane. Renders each model once per run on the chosen backend (Vulkan or OpenGL/EGL,
// no window), reads the frame back and writes it as a binary PPM plus one result line:
//   PASS|FAIL <model> <backend> <w>x<h> covered=<fraction of non-background pixels> mean=<r,g,b> ms=<load+render>
// Usage: gltfrender -a vulkan|opengl -o <outdir> [-s 512] <model.gltf|glb>...
// SPDX-License-Identifier: MIT
#include <backend/PixelBufferDescriptor.h>
#include <backend/platforms/PlatformEGLHeadless.h>
#include <filament/Camera.h>
#include <filament/Engine.h>
#include <filament/IndirectLight.h>
#include <filament/LightManager.h>
#include <filament/Renderer.h>
#include <filament/Scene.h>
#include <filament/SwapChain.h>
#include <filament/View.h>
#include <filament/Viewport.h>
#include <gltfio/AssetLoader.h>
#include <gltfio/FilamentAsset.h>
#include <gltfio/FilamentInstance.h>
#include <gltfio/Animator.h>
#include <gltfio/MaterialProvider.h>
#include <gltfio/ResourceLoader.h>
#include <gltfio/TextureProvider.h>
#include <utils/EntityManager.h>
#include <utils/NameComponentManager.h>
#include <math/vec3.h>
#include <math/vec4.h>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace filament;
using namespace filament::gltfio;
using filament::math::float3;

static std::vector<uint8_t> readFile(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(f), {});
}

int main(int argc, char** argv) {
    Engine::Backend backend = Engine::Backend::VULKAN;
    std::string out = ".", bname = "vulkan";
    uint32_t size = 512;
    std::vector<std::string> models;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "-a" && i + 1 < argc) {
            bname = argv[++i];
            backend = bname == "opengl" ? Engine::Backend::OPENGL : Engine::Backend::VULKAN;
        } else if (a == "-o" && i + 1 < argc) out = argv[++i];
        else if (a == "-s" && i + 1 < argc) size = uint32_t(std::stoul(argv[++i]));
        else models.push_back(a);
    }
    // OpenGL: surfaceless/device EGL (no window system); Vulkan: Filament's default headless Linux platform.
    filament::backend::PlatformEGLHeadless* eglHeadless = nullptr;
    Engine::Builder eb; eb.backend(backend);
    if (backend == Engine::Backend::OPENGL) { eglHeadless = new filament::backend::PlatformEGLHeadless(); eb.platform(eglHeadless); }
    Engine* engine = eb.build();
    if (!engine) { std::printf("FAIL - %s engine creation failed\n", bname.c_str()); return 2; }
    SwapChain* swap = engine->createSwapChain(size, size, SwapChain::CONFIG_READABLE);
    Renderer* renderer = engine->createRenderer();
    renderer->setClearOptions({ .clearColor = { 0.0f, 0.0f, 0.0f, 1.0f }, .clear = true });
    utils::NameComponentManager names(utils::EntityManager::get());
    MaterialProvider* materials = createJitShaderProvider(engine);
    TextureProvider* stb = createStbProvider(engine);
    TextureProvider* ktx2 = createKtx2Provider(engine);
    AssetLoader* loader = AssetLoader::create({ engine, materials, &names });

    // Lighting: one sun plus a uniform sky (first SH band), the same for every model.
    utils::Entity sun = utils::EntityManager::get().create();
    LightManager::Builder(LightManager::Type::SUN).color({ 1.0f, 1.0f, 1.0f }).intensity(80000.0f)
        .direction({ -0.4f, -1.0f, -0.6f }).castShadows(true).build(*engine, sun);
    const float3 sh[1] = { float3(1.0f) };
    IndirectLight* ibl = IndirectLight::Builder().irradiance(1, sh).intensity(25000.0f).build(*engine);

    int fails = 0;
    for (const std::string& path : models) {
        auto t0 = std::chrono::steady_clock::now();
        std::string base = path.substr(path.find_last_of('/') + 1);
        std::vector<uint8_t> data = readFile(path);
        FilamentAsset* asset = data.empty() ? nullptr : loader->createAsset(data.data(), uint32_t(data.size()));
        if (!asset) { std::printf("FAIL %s %s load failed\n", path.c_str(), bname.c_str()); std::fflush(stdout); fails++; continue; }
        ResourceLoader resources({ .engine = engine, .gltfPath = path.c_str(), .normalizeSkinningWeights = true });
        resources.addTextureProvider("image/png", stb);
        resources.addTextureProvider("image/jpeg", stb);
        resources.addTextureProvider("image/webp", stb);
        resources.addTextureProvider("image/ktx2", ktx2);
        if (!resources.loadResources(asset)) {
            std::printf("FAIL %s %s resources failed\n", path.c_str(), bname.c_str()); std::fflush(stdout);
            loader->destroyAsset(asset); fails++; continue;
        }
        asset->releaseSourceData();
        FilamentInstance* inst = asset->getInstance();
        if (Animator* an = inst->getAnimator()) {
            if (an->getAnimationCount() > 0) an->applyAnimation(0, 0.0f);
            an->updateBoneMatrices();
        }
        Scene* scene = engine->createScene();
        scene->addEntities(asset->getEntities(), asset->getEntityCount());
        scene->addEntity(sun);
        scene->setIndirectLight(ibl);
        utils::Entity camE = utils::EntityManager::get().create();
        Camera* cam = engine->createCamera(camE);
        Aabb box = asset->getBoundingBox();
        float3 c = box.center(), e = box.extent();
        float r = std::max(std::sqrt(e.x * e.x + e.y * e.y + e.z * e.z), 1e-3f);
        cam->setProjection(40.0, 1.0, r * 0.05, r * 20.0);
        cam->lookAt(c + float3(0.0f, r * 0.35f, r * 2.6f), c, { 0.0f, 1.0f, 0.0f });
        cam->setExposure(16.0f, 1.0f / 125.0f, 100.0f);
        View* view = engine->createView();
        view->setScene(scene);
        view->setCamera(cam);
        view->setViewport({ 0, 0, size, size });
        view->setPostProcessingEnabled(true);

        std::vector<uint8_t> px(size_t(size) * size * 4, 0);
        bool got = false;
        for (int frame = 0; frame < 4; frame++) {
            if (renderer->beginFrame(swap)) {
                renderer->render(view);
                if (frame == 3) {
                    renderer->readPixels(0, 0, size, size, backend::PixelBufferDescriptor(px.data(), px.size(),
                        backend::PixelDataFormat::RGBA, backend::PixelDataType::UBYTE,
                        [](void*, size_t, void* user) { *static_cast<bool*>(user) = true; }, &got));
                }
                renderer->endFrame();
            }
            engine->flushAndWait();
        }
        engine->flushAndWait();
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        size_t covered = 0; double sum[3] = { 0, 0, 0 };
        for (size_t i = 0; i < size_t(size) * size; i++) {
            const uint8_t* p = &px[i * 4];
            if (p[0] | p[1] | p[2]) covered++;
            for (int k = 0; k < 3; k++) sum[k] += p[k];
        }
        double n = double(size) * size;
        std::string ppm = out + "/" + base + "." + bname + ".ppm";
        if (FILE* f = std::fopen(ppm.c_str(), "wb")) {
            std::fprintf(f, "P6\n%u %u\n255\n", size, size);
            for (uint32_t y = 0; y < size; y++)        // readPixels is bottom-up
                for (uint32_t x = 0; x < size; x++) std::fwrite(&px[((size - 1 - y) * size + x) * 4], 1, 3, f);
            std::fclose(f);
        }
        bool ok = got && covered > 0;
        std::printf("%s %s %s %ux%u covered=%.4f mean=%.1f,%.1f,%.1f ms=%.0f\n", ok ? "PASS" : "FAIL", path.c_str(),
                    bname.c_str(), size, size, covered / n, sum[0] / n, sum[1] / n, sum[2] / n, ms);
        std::fflush(stdout);
        if (!ok) fails++;
        engine->destroy(view);
        engine->destroyCameraComponent(camE);
        utils::EntityManager::get().destroy(camE);
        engine->destroy(scene);
        loader->destroyAsset(asset);
    }
    engine->destroy(ibl);
    engine->destroy(sun);
    loader->destroy(&loader);
    delete stb; delete ktx2;
    materials->destroyMaterials();
    delete materials;
    engine->destroy(renderer);
    engine->destroy(swap);
    Engine::destroy(&engine);
    delete eglHeadless;
    return fails ? 1 : 0;
}
