extends CompositorEffect
## Draws a ball or a hair, at `at`, over the picture: see gate.gd.

const SOURCE := """
#include <metal_stdlib>
#include <metal_raytracing>
using namespace metal;
using namespace metal::raytracing;

struct Params { float2 size; float red; float pad; };
struct Hit { bool accept [[accept_intersection]]; float t [[distance]]; };

// (a ball of radius 0.4 about the box's middle)
[[intersection(bounding_box, instancing)]]
Hit ball(float3 o [[origin]], float3 d [[direction]], float near [[min_distance]], float far [[max_distance]]) {
	float b = dot(o, d), c = dot(o, o) - 0.16, q = b * b - c;
	if (q < 0.0) { return { false, 0.0 }; }
	float t = -b - sqrt(q);
	return { t >= near && t <= far, t };
}

ray look(uint2 at, float2 size) {
	float2 p = (float2(at) + 0.5) / size * 2.0 - 1.0;
	return ray(float3(p.x * 1.6, -p.y * 0.9, 5.0), float3(0, 0, -1), 0.0, 100.0);
}

kernel void draw_ball(uint2 at [[thread_position_in_grid]], instance_acceleration_structure scene [[buffer(0)]],
		intersection_function_table<instancing> table [[buffer(1)]], constant Params &p [[buffer(2)]],
		texture2d<float, access::write> picture [[texture(0)]]) {
	intersector<instancing> find;
	find.accept_any_intersection(true);
	if (find.intersect(look(at, p.size), scene, 0xff, table).type != intersection_type::none) {
		picture.write(float4(p.red, 0, 0, 1), at);
	}
}

kernel void draw_hair(uint2 at [[thread_position_in_grid]], instance_acceleration_structure scene [[buffer(0)]],
		constant Params &p [[buffer(2)]], texture2d<float, access::write> picture [[texture(0)]]) {
	intersector<instancing, curve_data> find;
	find.assume_geometry_type(geometry_type::curve);
	find.accept_any_intersection(true);
	if (find.intersect(look(at, p.size), scene, 0xff).type != intersection_type::none) {
		picture.write(float4(p.red, 0, 0, 1), at);
	}
}
"""

var shape := "ball"
var at := 0.0
var plant := ""
var error := ""
var usec := 0.0
var _rt: RefCounted
var _scene := {}
var _program := {}


func _init() -> void:
	effect_callback_type = EFFECT_CALLBACK_TYPE_POST_TRANSPARENT


func _ready_once() -> bool:
	if _rt != null:
		return error == ""
	_rt = ClassDB.instantiate("MetalRayTracing")
	if not _rt.compile(SOURCE):
		error = _rt.get_error()
		return false
	var box: int = _rt.blas_boxes(PackedVector3Array([Vector3(-0.4, -0.4, -0.4), Vector3(0.4, 0.4, 0.4)]))
	var points := PackedVector3Array()
	var radii := PackedFloat32Array()
	for i in 6:
		points.append(Vector3(0, -0.8 + 0.32 * i, 0))
		radii.append(0.06)
	var hair: int = _rt.blas_curves(points, radii, PackedInt32Array([0, 1, 2]))
	_scene = { "ball": _rt.tlas([{ "as": box }], { "dynamic": true }), "hair": _rt.tlas([{ "as": hair }], { "dynamic": true }) }
	_program = {
		"ball": _rt.frame_program("draw_ball", [_scene.ball, { "ift": PackedStringArray(["ball"]) }]),
		"hair": _rt.frame_program("draw_hair", [_scene.hair]),
	}
	if _program.ball == 0 or _program.hair == 0:
		error = "no program: " + _rt.get_error()
	return error == ""


func _render_callback(_type: int, data: RenderData) -> void:
	if not _ready_once():
		return
	var buffers := data.get_render_scene_buffers() as RenderSceneBuffersRD
	var size := buffers.get_internal_size()
	var start := Time.get_ticks_usec()
	if plant != "move" and not _rt.frame_move(_scene[shape], PackedFloat32Array([1, 0, 0, at, 0, 1, 0, 0, 0, 0, 1, 0])):
		error = _rt.get_error()
	var params := PackedFloat32Array([size.x, size.y, 0.0 if plant == "bytes" else 1.0, 0.0]).to_byte_array()
	if not _rt.frame_dispatch(_program[shape], Vector3i(size.x, size.y, 1), { 2: params }, [buffers.get_color_layer(0)]):
		error = _rt.get_error()
	usec = Time.get_ticks_usec() - start
