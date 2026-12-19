// The kinds of ground: what the ground shows and the grass grows on.
uniform sampler2D normals : filter_linear_mipmap, repeat_disable;
uniform sampler2D grain : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D mask : filter_linear, repeat_disable;
uniform bool masked = false;
uniform bool from_land = false; // the mask is a CommandLand's: where it is all 0 is kind 4, and kinds lie by slope and height too
uniform vec4 layer_colour[5] : source_color;
uniform vec4 layer_second[5] : source_color;
uniform vec4 layer_where[5]; // slope from, to; height from, to
uniform vec4 layer_feel[5]; // roughness; how softly it ends; its texture's metres (0: none); 1: the texture takes the layer's colours
uniform vec3 layer_page[5]; // which of the textures is its colour, and its bumps (-1: none); how much patches of it turn
uniform sampler2DArray layer_maps : source_color, filter_linear_mipmap_anisotropic, repeat_enable;

uniform bool pictured = false;
uniform vec4 picture_fit = vec4(1.0); // tiles across, tiles down, and how much of a tile is not rim, and the rim
uniform sampler2DArray picture_pages : source_color, filter_linear_mipmap_anisotropic, repeat_disable;
uniform sampler2D picture_table : filter_nearest, repeat_disable; // for each square of land: which tile, and how many squares it covers

// the picture there; its alpha is 0 if none of it is loaded yet
vec4 painted(vec2 p, vec2 dx, vec2 dy) {
	vec2 q = clamp(p, 0.0, 0.99999) * picture_fit.xy;
	vec2 entry = floor(texelFetch(picture_table, ivec2(q), 0).rg * 255.0 + 0.5);
	float covers = exp2(entry.y);
	vec2 k = picture_fit.xy / covers * picture_fit.z;
	vec4 c = textureGrad(picture_pages, vec3(picture_fit.w + fract(q / covers) * picture_fit.z, entry.x), dx * k, dy * k);
	return vec4(c.rgb, 1.0 - step(254.5, entry.x));
}

vec3 chance(ivec2 cell) {
	uvec2 q = uvec2(cell) * uvec2(1597334673u, 3812015801u);
	uint n = (q.x ^ q.y) * 1597334673u;
	n ^= n >> 15u;
	return vec3(uvec3(n, n * 2869860233u, n * 3266489917u) >> uvec3(16u)) / 65535.0;
}

// patterns hundreds and thousands of metres across, so that no two places are alike
vec4 widely(vec2 p) {
	return textureLod(grain, mat2(vec2(0.82, 0.57), vec2(-0.57, 0.82)) * p / (1370.0 * METRE) + 0.3, 0.0);
}
vec4 widest(vec2 p) {
	return textureLod(grain, mat2(vec2(0.45, -0.89), vec2(0.89, 0.45)) * p / (4100.0 * METRE) + 0.7, 0.0);
}

float lies(vec4 where, float soft, float slope, float high, float bumps) {
	float s = slope + bumps * soft;
	float a = smoothstep(where.x - soft, where.x + soft, s) * (1.0 - smoothstep(where.y - soft, where.y + soft, s) * step(where.y, 89.0));
	float y = high + bumps * soft * METRE * 2.0;
	return (where.x <= 0.0 ? 1.0 - (1.0 - a) * step(where.y, 89.0) : a) * smoothstep(where.z - soft * METRE, where.z + soft * METRE, y) * (1.0 - smoothstep(where.w - soft * METRE, where.w + soft * METRE, y));
}

// how much kind k (1 to 4) lies over those before it; m: the mask there
float covers(int k, vec4 m, float slope, float high, float bumps) {
	float w = lies(layer_where[k], layer_feel[k].y, slope, high, bumps);
	if (!masked) {
		return w;
	}
	float v = k < 4 ? m[k] : from_land ? clamp(1.0 - dot(m, vec4(1.0)), 0.0, 1.0) : 0.0;
	v = (1.0 - exp(-4.0 * v * v)) * step(0.004, v);
	return from_land ? max(w, v) : v;
}
