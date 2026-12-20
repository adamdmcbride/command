// The same river centreline drives relief, the flight, forest limits and mist.
struct Landscape {
    uint32_t seed = 42;
    float rnd() {
        seed = seed * 1664525u + 1013904223u;
        return float(seed >> 8) / 16777216.f;
    }
    Ref<MultiMesh> spray, fall, bodies, wings;
    static constexpr int birds = 9;
    void flock(Node *root) {
        Ref<StandardMaterial3D> plumage;
        plumage.instantiate();
        plumage->set_albedo(Color(0.14, 0.16, 0.18));
        plumage->set_roughness(0.8);
        plumage->set_cull_mode(BaseMaterial3D::CULL_DISABLED);
        Ref<SphereMesh> body;
        body.instantiate();
        body->set_radial_segments(12);
        body->set_rings(6);
        body->set_material(plumage);
        bodies = batch(root, body, birds, true);
        PackedVector3Array vertices, normals;
        const Vector3 sections[] = {{0, 0, -0.1},     {0, 0, 0.14},    {0.45, 0.055, -0.17}, {0.42, 0.05, 0.09},
                                    {0.88, 0, -0.07}, {0.84, 0, 0.08}, {1.12, 0.04, 0.21}};
        for (int i : {0, 2, 1, 1, 2, 3, 2, 4, 3, 3, 4, 5, 4, 6, 5}) {
            vertices.push_back(sections[i]);
            normals.push_back(Vector3(0, 1, 0));
        }
        Array data;
        data.resize(Mesh::ARRAY_MAX);
        data[Mesh::ARRAY_VERTEX] = vertices;
        data[Mesh::ARRAY_NORMAL] = normals;
        Ref<ArrayMesh> wing;
        wing.instantiate();
        wing->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, data);
        wing->surface_set_material(0, plumage);
        wings = batch(root, wing, birds * 2, true);
    }
    void glide(float t) {
        for (int i = 0; i < birds; i++) {
            float z = 101.f - 12.5f * t + 2.1f * i;
            float x = flight_river(z) + (i % 2 ? 1.f : -1.f) * (0.8f + 0.6f * i);
            float y = 5.2f + 0.45f * i + std::sin(t * 1.8f + i);
            Vector3 p(x, y, z);
            Vector3 dir(flight_river(z - 1) - flight_river(z + 1), 0.25f * std::cos(t * 1.8f + i), -2);
            float tilt = 0.33f * std::sin(z * 0.055f);
            Basis turn = Basis::looking_at(dir, Vector3(0, 1, 0)) * Basis(Vector3(0, 0, 1), tilt);
            bodies->set_instance_transform(i, Transform3D(turn * Basis().scaled(Vector3(0.16, 0.13, 0.6)), p));
            float angle = 0.13f + 0.55f * std::sin(17 * t + 2 * i) * std::max(0.f, std::sin(2.2f * t + i * 0.7f));
            for (int j = 0; j < 2; j++) {
                float side = j ? 1.f : -1.f;
                Basis flap = Basis(Vector3(0, 0, 1), side * angle) * Basis().scaled(Vector3(side, 1, 1));
                wings->set_instance_transform(2 * i + j, Transform3D(turn * flap, p));
            }
        }
    }
    Ref<ShaderMaterial> water;
    std::vector<Vector3> jets;
    std::vector<Vector3> stones;
    Vector3 pool;
    ObjectID audio;

    PackedVector4Array track() const {
        PackedVector4Array keys;
        for (int i = 0; i <= 32; i++) {
            float z = 180.f - 11.25f * i;
            float dive = std::max(0.f, 1.f - i / 11.f);
            float rise = std::max(0.f, (i - 24.f) / 8.f);
            float y = 3.1f + 65 * dive * dive + 43 * rise * rise + 0.75f * std::sin(i * 0.69f);
            float focus = std::exp(-0.45f * (i - 6) * (i - 6));
            keys.push_back(Vector4(flight_river(z), y, z, 66 - 16 * focus + 6 * std::sin(i * 0.23f)));
        }
        return keys;
    }

    // A baked cutout keeps individual branch tips visible at the edge of a
    // stand. Crossed planes share one texture and cast the same cutout shadow.
    Ref<ArrayMesh> fir(int planes) {
        constexpr int w = 256, h = 512;
        auto pic = Image::create_empty(w, h, false, Image::FORMAT_RGBA8);
        pic->fill(Color(0.12, 0.19, 0.12, 0));
        auto dab = [&](int x, int y, int r, Color c) {
            for (int a = -r; a <= r; a++)
                for (int b = -r; b <= r; b++)
                    if (a * a + b * b <= r * r && x + a >= 0 && x + a < w && y + b >= 0 && y + b < h)
                        pic->set_pixel(x + a, y + b, c);
        };
        for (int j = 0; j < h; j++)
            dab(w / 2, j, 1 + j / 105, Color(0.20, 0.14, 0.09));
        for (int j = 15; j >= 0; j--)
            for (int side : {-1, 1}) {
                for (int fan = 0; fan < 5; fan++) {
                    float width = (11 + j * 6.7f) * (0.4f + 0.64f * rnd());
                    float y = 12 + j * 26 + 18 * rnd();
                    float droop = (0.14f + rnd() * 0.44f) * width;
                    for (int k = 0; k < width; k++) {
                        float f = k / width;
                        int x = w / 2 + k * side, v = int(y + droop * f * (1.6f - f));
                        dab(x, v, 1, Color(0.12, 0.15, 0.07));
                        float shade = (0.53f + 0.44f * rnd() + 0.24f * f) * (1.f - 0.015f * j);
                        Color c(0.23 * shade, 0.36 * shade, 0.19 * shade);
                        int length = int((0.5 + rnd()) * (1 - f) * (10 + 0.15f * width)) + 2;
                        for (int b = 0; b < length; b++) {
                            int off = x + side * (b / 2 + int(rnd() * 4));
                            dab(off, v - b, 1, c);
                            if (rnd() > 0.28)
                                dab(off, v + b / 3, 1, Color(c.r * 0.6, c.g * 0.65, c.b * 0.7));
                        }
                    }
                }
            }
        pic->generate_mipmaps();
        Ref<StandardMaterial3D> mat;
        mat.instantiate();
        mat->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, ImageTexture::create_from_image(pic));
        mat->set_cull_mode(BaseMaterial3D::CULL_DISABLED);
        mat->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA_SCISSOR);
        mat->set_alpha_scissor_threshold(0.32);
        mat->set_roughness(1);
        PackedVector3Array pts, normals;
        PackedVector2Array uv;
        PackedInt32Array indices;
        for (int i = 0; i < planes; i++) {
            float a = 3.141592654f * i / planes;
            Vector3 right(std::cos(a), 0, std::sin(a));
            for (int index = 0; index < 4; ++index) {
                float x = index % 2 - 0.5f, y = index / 2;
                pts.push_back(right * (x * 0.51f) + Vector3(0, y * 1.06f - 0.06f, 0));
                normals.push_back((right * x + Vector3(0, 0.65, 0)).normalized());
                uv.push_back(Vector2(x + 0.5, 1 - y));
            }
            for (int j : {0, 1, 2, 2, 1, 3})
                indices.push_back(4 * i + j);
        }
        Array data;
        data.resize(Mesh::ARRAY_MAX);
        data[Mesh::ARRAY_VERTEX] = pts;
        data[Mesh::ARRAY_NORMAL] = normals;
        data[Mesh::ARRAY_TEX_UV] = uv;
        data[Mesh::ARRAY_INDEX] = indices;
        Ref<ArrayMesh> mesh;
        mesh.instantiate();
        mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, data);
        mesh->surface_set_material(0, mat);
        return mesh;
    }

    Ref<ArrayMesh> granite() {
        PackedVector3Array pts, normals;
        PackedVector3Array rings;
        PackedInt32Array faces;
        for (int j = 0; j < 5; j++)
            for (int i = 0; i < 13; i++) {
                float a = 6.283185307f * i / 13 + 0.09f * j;
                float r = (1.03f - 0.046f * j * j) * (0.75f + 0.36f * rnd());
                rings.push_back(Vector3(std::cos(a) * r + 0.045 * j, -0.52 + 0.31 * j + 0.17 * rnd(), std::sin(a) * r));
            }
        const int peak = rings.size();
        rings.push_back(Vector3(0.18, 0.91, 0));
        auto tri = [&](int a, int b, int c) {
            Vector3 n = (rings[c] - rings[a]).cross(rings[b] - rings[a]).normalized();
            for (int p : {a, b, c}) {
                faces.push_back(p);
                pts.push_back(rings[p]);
                normals.push_back(n);
            }
        };
        for (int i = 0; i < 13; i++) {
            int k = (i + 1) % 13;
            for (int j = 0; j < 4; j++) {
                const int a = j * 13 + i, b = j * 13 + k;
                tri(a, b, a + 13);
                tri(b, b + 13, a + 13);
            }
            tri(52 + i, 52 + k, peak);
        }
        auto tex = Image::create_empty(256, 256, false, Image::FORMAT_RGB8);
        for (int y = 0; y < 256; y++)
            for (int x = 0; x < 256; x++) {
                float u = x * 0.02454369f, v = y * 0.02454369f;
                float crack = std::abs(std::sin(4 * u + 3 * v + std::sin(v * 7) + 0.4 * std::sin(u * 19)));
                float f = 0.30f + 0.19f * rnd() + 0.12f * crack + 0.07f * std::sin(10 * v + std::sin(u * 6) * 2);
                if (crack < 0.1f)
                    f *= 0.55f;
                tex->set_pixel(x, y, Color(f, f * 0.995, f * 0.96));
            }
        tex->generate_mipmaps();
        Ref<StandardMaterial3D> mat;
        mat.instantiate();
        mat->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, ImageTexture::create_from_image(tex));
        mat->set_flag(BaseMaterial3D::FLAG_UV1_USE_TRIPLANAR, true);
        mat->set_flag(BaseMaterial3D::FLAG_UV1_USE_WORLD_TRIPLANAR, true);
        mat->set_uv1_scale(Vector3(0.18, 0.18, 0.18));
        mat->set_roughness(0.93);
        // Position-only passes can share every ring vertex. Keep the split
        // face normals for all passes that shade the rock.
        Array depth;
        depth.resize(Mesh::ARRAY_MAX);
        depth[Mesh::ARRAY_VERTEX] = rings;
        depth[Mesh::ARRAY_INDEX] = faces;
        Ref<ArrayMesh> shadow;
        shadow.instantiate();
        shadow->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, depth);
        Array data;
        data.resize(Mesh::ARRAY_MAX);
        data[Mesh::ARRAY_VERTEX] = pts;
        data[Mesh::ARRAY_NORMAL] = normals;
        Ref<ArrayMesh> mesh;
        mesh.instantiate();
        mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, data);
        mesh->surface_set_material(0, mat);
        mesh->set_shadow_mesh(shadow);
        return mesh;
    }

    void wakes() {
        if (water.is_null())
            return;
        auto ripples = Image::create_empty(1024, 1024, false, Image::FORMAT_RG8);
        ripples->fill(Color(0.5, 0, 0));
        // The red channel supplies slope. The green drives moving foam in the
        // existing water material. Only the static obstruction field is baked.
        auto wake = [&](Vector3 p, float radius) {
            int x = int(512 + p.x * 2), y = int(512 + p.z * 2);
            for (int j = -3; j <= 16; j++)
                for (int i = -10; i <= 10; i++) {
                    float down = j * 0.5f / radius;
                    float edge = std::abs(i * 0.5f) / radius - 0.6f - 0.21f * down;
                    float f = std::exp(-edge * edge * 2.5f - 0.06f * down * down);
                    Color was = ripples->get_pixel(x + i, y + j);
                    ripples->set_pixel(x + i, y + j, Color(0.5 + 0.13 * f * std::cos(edge * 4), std::max(was.g, f), 0));
                }
        };
        for (auto p : stones)
            wake(p, 1);
        wake(pool, 3);
        water->set_shader_parameter("ripples", ImageTexture::create_from_image(ripples));
        water->set_shader_parameter("ripple_fit", Vector4(-256, -256, 1. / 512, 1));
        water->set_shader_parameter("drift", Vector2(0.05, 1.35));
    }
    Ref<MultiMesh> batch(Node *root, const Ref<Mesh> &mesh, int count, bool shadow) {
        Ref<MultiMesh> m;
        m.instantiate();
        m->set_transform_format(MultiMesh::TRANSFORM_3D);
        m->set_mesh(mesh);
        m->set_instance_count(count);
        auto *node = memnew(MultiMeshInstance3D);
        node->set_multimesh(m);
        if (!shadow)
            node->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
        root->add_child(node);
        return m;
    }
    Ref<QuadMesh> plume(float opacity) {
        auto image = Image::create_empty(64, 64, false, Image::FORMAT_RGBA8);
        for (int y = 0; y < 64; y++)
            for (int x = 0; x < 64; x++) {
                float dx = (x - 31.5f) / 32, dy = (y - 31.5f) / 32;
                float a = std::max(0.f, 1 - dx * dx - dy * dy);
                image->set_pixel(x, y, Color(0.86, 0.94, 0.97, opacity * a * a * (0.65f + 0.35f * rnd())));
            }
        image->generate_mipmaps();
        Ref<StandardMaterial3D> mat;
        mat.instantiate();
        mat->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
        mat->set_billboard_mode(BaseMaterial3D::BILLBOARD_ENABLED);
        mat->set_flag(BaseMaterial3D::FLAG_BILLBOARD_KEEP_SCALE, true);
        mat->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, ImageTexture::create_from_image(image));
        mat->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
        Ref<QuadMesh> q;
        q.instantiate();
        q->set_material(mat);
        return q;
    }
    static PackedFloat32Array alpine(uint32_t seed) {
        PackedFloat32Array heights;
        heights.resize(513 * 513);
        flight_land(heights.ptrw(), seed);
        return heights;
    }
    // The showcase builds its entire landscape once. Let the compiler drop
    // absent maps from every pass without changing the shared editor shaders.
    static bool procedural(const Ref<ShaderMaterial> &material, bool grass) {
        if (material.is_null() || material->get_shader().is_null())
            return false;
        const Ref<Shader> source = material->get_shader();
        const String original = source->get_code();
        String code = original;
        const String page = grass ? "layer_page[0].x >= 0.0" : "layer_page[k].x >= 0.0";
        if (!code.contains(page) || !code.contains("uniform bool pictured = false;"))
            return false;
        for (const char *name : {"mask", "layer_maps", "picture_pages", "land_normal", "glow", "baked", "flow_map"})
            if (material->get_shader_parameter(name).get_type() == Variant::OBJECT)
                return false;
        // CommandGround owns one source per material family. Reuse the compiled
        // variant until the source changes or the renderer releases its shaders.
        const StringName key = grass ? "_flight_grass" : "_flight_ground";
        Dictionary cached = source->get_meta(key, Dictionary());
        Ref<Shader> variant = cached.get("shader", Variant());
        if (variant.is_valid() && cached.get("source", Variant()) == Variant(original)) {
            material->set_shader(variant);
            UtilityFunctions::print("FLIGHT_SHADER reused=", grass ? "grass" : "ground");
            return true;
        }
        code = code.replace(page, "false");
        for (const char *feature : {"masked", "from_land", "pictured", "tiled", "baked_on"}) {
            const String declaration = String("bool ") + feature + " = false;";
            code = code.replace("uniform " + declaration, "const " + declaration);
        }
        for (const char *feature : {"land_normal_depth", "glow_strength", "picture_rock"}) {
            const String declaration = String("float ") + feature + " = 0.0;";
            code = code.replace("uniform " + declaration, "const " + declaration);
        }
        code = code.replace("uniform vec4 flow_fit = vec4(0.0);", "const vec4 flow_fit = vec4(0.0);");
        variant.instantiate();
        variant->set_code(code);
        variant->set_meta("_flight_procedural", true);
        cached["source"] = original;
        cached["shader"] = variant;
        source->set_meta(key, cached);
        material->set_shader(variant);
        return true;
    }

    void build(Node *root, Node3D *ground, uint32_t terrain_seed) {
        seed = terrain_seed;
        auto heights = alpine(seed);
        ground->set_position(Vector3(-256, 0, -256));
        ground->call("set_heights", heights, 513, 513, 1.);
        ground->call("set_layer", 0, Color(0.19, 0.30, 0.14), Color(0.38, 0.43, 0.21), 0.92);
        ground->call("set_layer", 1, Color(0.21, 0.23, 0.25), Color(0.52, 0.49, 0.42), 0.88);
        ground->call("set_layer_where", 1, Vector2(32, 90), Vector2(-10, 400), 6.);
        ground->call("set_layer", 2, Color(0.40, 0.35, 0.26), Color(0.67, 0.62, 0.49), 0.8);
        ground->call("set_layer_where", 2, Vector2(0, 90), Vector2(-10, 0.67), 0.42);
        ground->call("set_layer", 3, Color(0.74, 0.82, 0.89), Color(0.98, 0.99, 1), 0.8);
        ground->call("set_layer_where", 3, Vector2(0, 49), Vector2(73, 350), 11.);
        ground->call("set_grass", 0.39);
        bool terrain_variant = procedural(ground->call("get_material"), false);
        bool grass_variant = false;
        for (int i = 0; i < ground->get_child_count(true) && !grass_variant; ++i) {
            auto *tile = Object::cast_to<MultiMeshInstance3D>(ground->get_child(i, true));
            if (tile)
                grass_variant = procedural(tile->get_material_override(), true);
        }
        UtilityFunctions::print("FLIGHT_MATERIAL terrain=", terrain_variant, " grass=", grass_variant);
        ground->call("set_water", 0., 5., 1.4, 0.);
        ground->call("set_water_colours", Color(0.12, 0.48, 0.43), Color(0.02, 0.17, 0.24), Color(0.91, 0.97, 1));
        ground->call("set_waves", 0.29);
        water = ground->call("get_water_material");
        auto height = [&](float x, float z) {
            return float(double(ground->call("height_at", Vector2(x + 256, z + 256))));
        };
        pool = Vector3(flight_river(-36) + 10, 0, -36);
        // One seed's immutable caster meshes per scene tree. Never retain
        // nodes, lights or shadow maps. Moving cascades still render each frame.
        auto *tree = root->get_tree();
        const StringName key("_highwater_casters");
        Dictionary cache = tree->get_meta(key, Dictionary());
        Ref<ArrayMesh> rock = cache.get("rock", Variant()), near = cache.get("near", Variant()),
                       far = cache.get("far", Variant());
        if (rock.is_valid() && near.is_valid() && far.is_valid() && cache.has("next") &&
            int64_t(cache.get("seed", -1)) == seed) {
            seed = uint32_t(cache["next"]);
            UtilityFunctions::print("FLIGHT_CASTERS reused=true");
        } else {
            cache["seed"] = seed;
            rock = granite();
            near = fir(3);
            far = fir(2);
            cache["next"] = seed;
            cache["rock"] = rock;
            cache["near"] = near;
            cache["far"] = far;
            tree->set_meta(key, cache);
            UtilityFunctions::print("FLIGHT_CASTERS reused=false");
        }
        // Spatial batches retain frustum culling, unlike a single valley-wide AABB.
        for (int sector = -4; sector < 4; sector++) {
            // Separate banks and split the distant slopes from the channel.
            // A single box spanning the river intersects almost every cascade.
            std::array<std::vector<Transform3D>, 12> group;
            for (int i = 0; i < 1550; i++) {
                float z = (sector + rnd()) * 56;
                float side = rnd() > 0.5 ? 1 : -1;
                float bias = rnd();
                float d = 8 + bias * rnd() * 119;
                float x = flight_river(z) + side * d;
                float y = height(x, z);
                if (std::abs(z + 36) < 5 && side > 0 && d < 43)
                    continue;
                float band = std::sin(0.22 * x) + std::sin(0.15 * z + 0.05 * x);
                bool tree = y > 0.85 && y < 46 && d > 15 && band + rnd() * 1.9 > 0.52;
                if (!tree && rnd() > 0.32f)
                    continue;
                float size = rnd();
                float scale = tree ? 3 + 8 * size : 0.21 + std::min(4.f, d * 0.105f) * size * rnd();
                if (y < -scale * 0.52)
                    continue;
                Vector3 p(x, y - (tree ? 0.18f : 0.f), z);
                if (!tree && y < 0.4 && scale > 0.7)
                    stones.push_back(p);
                Vector3 sizes =
                    tree ? Vector3(scale, scale, scale) : Vector3(scale, scale * (0.6 + rnd()), scale * 0.8);
                int layer = tree ? (d < 40 ? 0 : 1) : 2;
                int bank = (side > 0 ? 1 : 0) + (d >= 56 ? 2 : 0);
                group[3 * bank + layer].emplace_back(Basis(Vector3(0, 1, 0), rnd() * 6.28).scaled(sizes), p);
            }
            for (int bucket = 0; bucket < int(group.size()); ++bucket) {
                int k = bucket % 3;
                auto &g = group[bucket];
                if (g.empty())
                    continue;
                // The rail runs down -Z. Submit nearby occluders first, once
                // at construction, without changing the seeded placements.
                std::sort(g.begin(), g.end(), [](const Transform3D &a, const Transform3D &b) {
                    return a.origin.z > b.origin.z;
                });
                auto m = batch(root, k == 0 ? near : k == 1 ? far : rock, int(g.size()), k != 1);
                for (int j = 0; j < int(g.size()); j++)
                    m->set_instance_transform(j, g[j]);
            }
        }
        UtilityFunctions::print("FLIGHT_PLACEMENT state=", seed, " stones=", int(stones.size()));
        auto cliff = batch(root, rock, 48, true);
        for (int i = 0; i < 48; i++) {
            float h = 8 + 7 * rnd();
            float side = 10 + 10 * rnd();
            float along = 24 * rnd() - 12;
            Vector3 p = pool + Vector3(side, h * 0.34, along);
            cliff->set_instance_transform(i,
                                          Transform3D(Basis(Vector3(0, 1, 0), rnd() * 6).scaled(Vector3(5, h, 4)), p));
        }
        flock(root);
        wakes();
        fall = batch(root, plume(0.43), 172, false);
        spray = batch(root, plume(0.21), 64 + int(stones.size()), false);
        for (int i = 0; i < fall->get_instance_count() + spray->get_instance_count(); i++) {
            float x = rnd(), y = rnd(), z = rnd();
            jets.emplace_back(x, y, z);
        }
    }
    void animate(double t) {
        glide(t);
        if (water.is_valid())
            water->set_shader_parameter("clock", t);
        for (int i = 0; i < fall->get_instance_count(); i++) {
            Vector3 r = jets[i];
            double u = std::fmod(t * 0.56 + r.y, 1.);
            Vector3 at = pool + Vector3((1 - u) * 7 + r.x, 15 - 15 * u * u, (r.z - 0.5) * 5);
            fall->set_instance_transform(i, Transform3D(Basis().scaled(Vector3(0.74, 1.2 + 3 * u, 1)), at));
        }
        for (int i = 0; i < spray->get_instance_count(); i++) {
            Vector3 r = jets[i + fall->get_instance_count()];
            float u = std::fmod(t * 0.48 + r.y, 1.);
            float size = std::sin(u * 3.141592654f);
            bool mist = i < 64;
            Vector3 pos = mist ? pool + Vector3(-4 * u, 0.5 + u * 3 * r.x, 9 * (r.z - 0.5))
                               : stones[i - 64] + Vector3(r.x - 0.5, 0.17 - stones[i - 64].y, -0.65 - u * 2);
            Vector3 scale = mist ? Vector3(7, 4, 1) : Vector3(1.8, 0.42, 1);
            spray->set_instance_transform(i, Transform3D(Basis().scaled(scale * std::max(0.001f, size)), pos));
        }
    }
    bool sound(Node *root, const Rail &rail, bool offline, bool hold) {
        float cues[481][4];
        for (int i = 0; i <= 480; i++) {
            double t = i * rail.duration / 480;
            Vector3 p = rail.point(t), delta = pool - p;
            cues[i][0] = rail.speed(t);
            cues[i][1] = p.y;
            cues[i][2] = 1.f / (1.f + delta.length_squared() / 320);
            cues[i][3] = rail.direction(t).cross(Vector3(0, 1, 0)).dot(delta.normalized());
        }
        PackedByteArray data;
        int frames = int(48000 * rail.duration);
        data.resize(frames * 4);
        flight_mix(data.ptrw(), frames, cues, 481);
        Ref<AudioStreamWAV> wav;
        wav.instantiate();
        wav->set_format(AudioStreamWAV::FORMAT_16_BITS);
        wav->set_mix_rate(48000);
        wav->set_stereo(true);
        wav->set_data(data);
        if (offline)
            return wav->save_to_wav("user://highwater.wav") == OK;
        wav->set_loop_mode(AudioStreamWAV::LOOP_FORWARD);
        wav->set_loop_end(frames);
        auto *player = memnew(AudioStreamPlayer);
        root->add_child(player);
        player->set_stream(wav);
        if (!hold)
            player->play();
        audio = ref_id(player);
        return true;
    }
};
