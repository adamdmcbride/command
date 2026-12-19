// The light of a weak GPU's world shaders (unshaded: the engine's own light code is thousands of instructions a pixel, which these
// shaders were each told to do again): the sun, its colour and the ambient light, from the three globals the ground sets each quarter
// second from the scene's first DirectionalLight3D and its environment. The sun's shadows are not here: the ground's baked ones are.
global uniform vec4 command_sun; // the way to the sun (xyz)
global uniform vec4 command_sun_light; // its colour times its energy
global uniform vec4 command_ambient; // the ambient light's colour times its energy
global uniform vec4 command_horizon; // the sky's colour at the horizon: what water mirrors

// a lambert surface: `n` the way it faces (world), `shade` how much of the sun reaches it, `ao` of the ambient light
vec3 sunlit(vec3 albedo, vec3 n, float shade, float ao) {
	return albedo * (command_ambient.rgb * ao + command_sun_light.rgb * (max(dot(n, command_sun.xyz), 0.0) * shade));
}
