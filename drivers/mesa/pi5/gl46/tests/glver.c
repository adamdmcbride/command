// glver: core-profile context (EGL surfaceless): version, ARB_invalidate_subdata, the
// glInvalidateFramebuffer entry point, and which GL 4.1-4.6 core extensions are missing.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#define GL_GLEXT_PROTOTYPES 1
#include <GL/gl.h>
#include <GL/glext.h>
#include <stdio.h>
#include <string.h>
static const char *need[][2] = {
 {"4.1","GL_ARB_ES2_compatibility"},{"4.1","GL_ARB_get_program_binary"},{"4.1","GL_ARB_separate_shader_objects"},
 {"4.1","GL_ARB_shader_precision"},{"4.1","GL_ARB_vertex_attrib_64bit"},{"4.1","GL_ARB_viewport_array"},
 {"4.2","GL_ARB_base_instance"},{"4.2","GL_ARB_compressed_texture_pixel_storage"},{"4.2","GL_ARB_conservative_depth"},
 {"4.2","GL_ARB_internalformat_query"},{"4.2","GL_ARB_map_buffer_alignment"},{"4.2","GL_ARB_shader_atomic_counters"},
 {"4.2","GL_ARB_shader_image_load_store"},{"4.2","GL_ARB_shading_language_420pack"},{"4.2","GL_ARB_shading_language_packing"},
 {"4.2","GL_ARB_texture_compression_bptc"},{"4.2","GL_ARB_texture_storage"},{"4.2","GL_ARB_transform_feedback_instanced"},
 {"4.3","GL_ARB_arrays_of_arrays"},{"4.3","GL_ARB_clear_buffer_object"},{"4.3","GL_ARB_compute_shader"},{"4.3","GL_ARB_copy_image"},
 {"4.3","GL_KHR_debug"},{"4.3","GL_ARB_ES3_compatibility"},{"4.3","GL_ARB_explicit_uniform_location"},
 {"4.3","GL_ARB_fragment_layer_viewport"},{"4.3","GL_ARB_framebuffer_no_attachments"},{"4.3","GL_ARB_internalformat_query2"},
 {"4.3","GL_ARB_invalidate_subdata"},{"4.3","GL_ARB_multi_draw_indirect"},{"4.3","GL_ARB_program_interface_query"},
 {"4.3","GL_ARB_robust_buffer_access_behavior"},{"4.3","GL_ARB_shader_image_size"},{"4.3","GL_ARB_shader_storage_buffer_object"},
 {"4.3","GL_ARB_stencil_texturing"},{"4.3","GL_ARB_texture_buffer_range"},{"4.3","GL_ARB_texture_query_levels"},
 {"4.3","GL_ARB_texture_storage_multisample"},{"4.3","GL_ARB_texture_view"},{"4.3","GL_ARB_vertex_attrib_binding"},
 {"4.4","GL_ARB_buffer_storage"},{"4.4","GL_ARB_clear_texture"},{"4.4","GL_ARB_enhanced_layouts"},{"4.4","GL_ARB_multi_bind"},
 {"4.4","GL_ARB_query_buffer_object"},{"4.4","GL_ARB_texture_mirror_clamp_to_edge"},{"4.4","GL_ARB_texture_stencil8"},
 {"4.4","GL_ARB_vertex_type_10f_11f_11f_rev"},
 {"4.5","GL_ARB_clip_control"},{"4.5","GL_ARB_conditional_render_inverted"},{"4.5","GL_ARB_cull_distance"},
 {"4.5","GL_ARB_derivative_control"},{"4.5","GL_ARB_direct_state_access"},{"4.5","GL_ARB_get_texture_sub_image"},
 {"4.5","GL_ARB_shader_texture_image_samples"},{"4.5","GL_ARB_texture_barrier"},{"4.5","GL_KHR_context_flush_control"},
 {"4.5","GL_KHR_robustness"},
 {"4.6","GL_ARB_gl_spirv"},{"4.6","GL_ARB_indirect_parameters"},{"4.6","GL_ARB_pipeline_statistics_query"},
 {"4.6","GL_ARB_polygon_offset_clamp"},{"4.6","GL_ARB_shader_atomic_counter_ops"},{"4.6","GL_ARB_shader_draw_parameters"},
 {"4.6","GL_ARB_shader_group_vote"},{"4.6","GL_ARB_spirv_extensions"},{"4.6","GL_ARB_texture_filter_anisotropic"},
 {"4.6","GL_ARB_transform_feedback_overflow_query"},
};
int main(void)
{
    EGLDisplay d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
    eglInitialize(d, NULL, NULL); eglBindAPI(EGL_OPENGL_API);
    EGLint at[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 3, EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
    EGLContext c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, at);
    if (!eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) { puts("GLVER no context"); return 2; }
    printf("GLVER version %s\n", glGetString(GL_VERSION));
    GLint n = 0; glGetIntegerv(GL_NUM_EXTENSIONS, &n);
    for (unsigned k = 0; k < sizeof need / sizeof need[0]; k++) {
        int have = 0;
        for (GLint i = 0; i < n && !have; i++) have = !strcmp((const char *)glGetStringi(GL_EXTENSIONS, i), need[k][1]);
        if (!have || !strcmp(need[k][1], "GL_ARB_invalidate_subdata")) printf("GLVER %s %s %s\n", need[k][0], need[k][1], have ? "present" : "MISSING");
    }
    printf("GLVER glInvalidateFramebuffer proc %s\n", eglGetProcAddress("glInvalidateFramebuffer") ? "non-null" : "NULL");
    return 0;
}
