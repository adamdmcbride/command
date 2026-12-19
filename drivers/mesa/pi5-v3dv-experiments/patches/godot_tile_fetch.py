def sub(p,a,b,n=1):
    s=open(p).read(); assert s.count(a)>=1 and (n==0 or s.count(a)==n),(p,a,s.count(a)); open(p,"w").write(s.replace(a,b))
H="servers/rendering/shader_compiler.h"; C="servers/rendering/shader_compiler.cpp"
sub(H,"		bool uses_depth_texture = false;\n","		bool uses_depth_texture = false;\n		bool uses_tile_fetch_depth = false; // Reads only its own pixel of the depth, out of the tile: no copy.\n		bool uses_tile_fetch_color = false;\n")
sub(H,"		bool check_multiview_samplers = false;\n","		bool check_multiview_samplers = false;\n		bool tile_fetch = false; // texture(hint_depth/screen_texture, SCREEN_UV) reads the GPU's tile (framebuffer fetch).\n")
sub(C,"	r_gen_code.uses_depth_texture = false;\n","	r_gen_code.uses_depth_texture = false;\n	r_gen_code.uses_tile_fetch_depth = false;\n	r_gen_code.uses_tile_fetch_color = false;\n")
sub(C,"""					const bool is_internal_func = internal_functions.has(vnode->name);

""","""					const bool is_internal_func = internal_functions.has(vnode->name);

					// A shader that reads the depth or the picture at its own pixel only needs no copy of them on a tiled GPU.
					if (p_default_actions.tile_fetch && is_internal_func && onode->op == SL::OP_CALL && (vnode->name == "texture" || vnode->name == "textureLod") && onode->arguments.size() >= 3 && onode->arguments[1]->type == SL::Node::NODE_TYPE_VARIABLE && onode->arguments[2]->type == SL::Node::NODE_TYPE_VARIABLE) {
						const StringName tex = static_cast<const SL::VariableNode *>(onode->arguments[1])->name;
						const StringName uv = static_cast<const SL::VariableNode *>(onode->arguments[2])->name;
						const SL::ShaderNode::Uniform *u = uv == "SCREEN_UV" ? shader->uniforms.getptr(tex) : nullptr;
						if (u && u->filter < SL::FILTER_NEAREST_MIPMAP) {
							if (u->hint == SL::ShaderNode::Uniform::HINT_DEPTH_TEXTURE) {
								if (!r_gen_code.uses_tile_fetch_depth) {
									r_gen_code.uses_tile_fetch_depth = true;
									r_gen_code.defines.push_back("#define TILE_FETCH_DEPTH\\n");
								}
								code = "vec4(scene_depth_fetch(), 0.0, 0.0, 1.0)";
								break;
							}
							if (u->hint == SL::ShaderNode::Uniform::HINT_SCREEN_TEXTURE) {
								if (!r_gen_code.uses_tile_fetch_color) {
									r_gen_code.uses_tile_fetch_color = true;
									r_gen_code.defines.push_back("#define TILE_FETCH_COLOR\\n");
								}
								code = "scene_color_fetch()";
								if (actions.apply_luminance_multiplier && RS::get_singleton()->is_low_end()) {
									code = "(" + code + " / vec4(vec3(scene_data_block.data.luminance_multiplier), 1.0))";
								}
								break;
							}
						}
					}

""")
sub("drivers/gles3/storage/config.h","	bool external_texture_supported = false;\n","	bool external_texture_supported = false;\n	bool tile_fetch_supported = false; // Own-pixel depth and colour reads come out of the tile (tiled GPUs).\n")
sub("drivers/gles3/storage/config.cpp","""#ifdef ANDROID_ENABLED
	// These are GLES only""","""	tile_fetch_supported = extensions.has("GL_EXT_shader_framebuffer_fetch") && extensions.has("GL_ARM_shader_framebuffer_fetch_depth_stencil") && String::utf8((const char *)glGetString(GL_RENDERER)).begins_with("V3D") && OS::get_singleton()->get_environment("GODOT_GL_TILE_FETCH") != "0";
	if (tile_fetch_supported) {
		print_verbose("OpenGL: own-pixel depth and colour reads come out of the tile.");
	}

#ifdef ANDROID_ENABLED
	// These are GLES only""")
s=open("drivers/gles3/storage/config.cpp").read()
if "core/os/os.h" not in s:
    i=s.index('#include "'); i=s.index("\n",i)+1; s=s[:i]+'\n#include "core/os/os.h"\n'+s[i:]; open("drivers/gles3/storage/config.cpp","w").write(s)
sub("drivers/gles3/shader_gles3.cpp","""	builder.append("\\n"); //make sure defines begin at newline

	// Optional support for external""","""	builder.append("\\n"); //make sure defines begin at newline

	if (p_stage_type == StageType::STAGE_TYPE_FRAGMENT && GLES3::Config::get_singleton()->tile_fetch_supported) {
		for (int j = 0; j < p_version->custom_defines.size(); j++) {
			if (strstr(p_version->custom_defines[j].get_data(), "TILE_FETCH_COLOR")) {
				builder.append("#extension GL_EXT_shader_framebuffer_fetch : require\\n");
			} else if (strstr(p_version->custom_defines[j].get_data(), "TILE_FETCH_DEPTH")) {
				builder.append("#extension GL_ARM_shader_framebuffer_fetch_depth_stencil : require\\n");
			}
		}
	}

	// Optional support for external""")
M="drivers/gles3/storage/material_storage.cpp"
sub(M,"		actions.check_multiview_samplers = RasterizerGLES3::get_singleton()->is_xr_enabled();\n","		actions.check_multiview_samplers = RasterizerGLES3::get_singleton()->is_xr_enabled();\n		actions.tile_fetch = GLES3::Config::get_singleton()->tile_fetch_supported && !actions.check_multiview_samplers;\n")
sub(M,"	uses_depth_texture = gen_code.uses_depth_texture || uses_scene_depth;\n","""	uses_depth_texture = gen_code.uses_depth_texture;
	uses_tile_fetch = gen_code.uses_tile_fetch_depth || gen_code.uses_tile_fetch_color || uses_scene_depth;
	if (uses_scene_depth && !gen_code.uses_tile_fetch_depth) {
		if (GLES3::Config::get_singleton()->tile_fetch_supported && !RasterizerGLES3::get_singleton()->is_xr_enabled()) {
			gen_code.defines.push_back("#define TILE_FETCH_DEPTH\\n");
		} else {
			uses_depth_texture = true;
		}
	}
""")
sub(M,"	uses_depth_texture = false;\n	uses_normal_texture = false;\n","	uses_depth_texture = false;\n	uses_tile_fetch = false;\n	uses_normal_texture = false;\n")
sub(M,"uses_screen_texture || uses_depth_texture || uses_normal_texture;","uses_screen_texture || uses_depth_texture || uses_tile_fetch || uses_normal_texture;")
sub("drivers/gles3/storage/material_storage.h","	bool uses_depth_texture;\n","	bool uses_depth_texture;\n	bool uses_tile_fetch;\n")
sub("drivers/gles3/rasterizer_scene_gles3.cpp","p_material->shader_data->uses_depth_texture || p_material->shader_data->uses_normal_texture;","p_material->shader_data->uses_depth_texture || p_material->shader_data->uses_tile_fetch || p_material->shader_data->uses_normal_texture;")
G="drivers/gles3/shaders/scene.glsl"
sub(G,"""float scene_depth_fetch() {
	return texelFetch(""","""float scene_depth_fetch() {
#ifdef TILE_FETCH_DEPTH
	return gl_LastFragDepthARM;
#else
	return texelFetch(""")
s=open(G).read(); i=s.index("gl_LastFragDepthARM;"); j=s.index("\n}",i); s=s[:j]+"\n#endif"+s[j:]
a="// Normal color rendering.\nlayout(location = 0) out vec4 frag_color;\n"; assert s.count(a)==1
s=s.replace(a,"""// Normal color rendering.
#ifdef TILE_FETCH_COLOR
layout(location = 0) inout vec4 frag_color;
#define TILE_FETCH_COLOR_READY
#else
layout(location = 0) out vec4 frag_color;
#endif
""")
a="#endif // !RENDER_MOTION_VECTORS\n\n#endif // !RENDER_MATERIAL\n"; assert s.count(a)==1
s=s.replace(a,a+"""
#ifdef TILE_FETCH_COLOR
// The picture so far at this pixel (its output is written at the end of main()).
vec4 scene_color_fetch() {
#ifdef TILE_FETCH_COLOR_READY
	return frag_color;
#else
	return vec4(0.0);
#endif
}
#endif
""")
open(G,"w").write(s)
