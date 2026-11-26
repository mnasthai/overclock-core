shader_type spatial;
render_mode unshaded;

uniform vec4 glass_dark : source_color = vec4(0.054, 0.061, 0.119, 1.0);
uniform vec4 glass_light : source_color = vec4(0.137, 0.134, 0.226, 1.0);
uniform vec4 window_blue : source_color = vec4(0.265, 0.444, 0.516, 1.0);
uniform vec4 window_lilac : source_color = vec4(0.394, 0.301, 0.476, 1.0);
uniform vec4 window_warm : source_color = vec4(0.515, 0.362, 0.374, 1.0);
uniform vec4 distant_air : source_color = vec4(0.155, 0.119, 0.216, 1.0);
uniform vec2 dock_center;
varying vec3 metres;
varying vec3 face;
varying flat vec3 tint_key;

void vertex() {
	metres = VERTEX * vec3(length(MODEL_MATRIX[0].xyz), length(MODEL_MATRIX[1].xyz), length(MODEL_MATRIX[2].xyz));
	face = NORMAL;
	tint_key = MODEL_MATRIX[3].xyz;
}

float hash(vec2 p) {
	vec3 q = fract(p.xyx * vec3(0.117, 0.085, 0.119));
	q += dot(q, q.zyx + 29.93);
	return fract((q.x + q.y) * q.z);
}

void fragment() {
	vec2 uv = vec2(abs(face.x) > 0.5 ? metres.z : metres.x, metres.y);
	vec2 id = floor(uv / vec2(0.80, 0.79));
	vec2 cell = fract(uv / vec2(0.80, 0.79)) - 0.5;
	float aa = clamp(max(fwidth(uv.x), fwidth(uv.y)) * 0.55, 0.008, 0.125);
	float orientation = clamp(0.47 + face.z * 0.23 - face.x * 0.22 + face.y * 0.36, 0.0, 1.0);
	vec3 color = mix(glass_dark.rgb, glass_light.rgb, orientation);
	float balcony = 1.0 - smoothstep(0.024, 0.024 + aa, abs(mod(uv.y + 0.24, 3.16) - 1.58));
	color = mix(color, glass_light.rgb, balcony * 0.57);
	float mask = 1.0 - smoothstep(-aa, aa, max(abs(cell.x) - 0.305, abs(cell.y) - 0.138));
	float room = hash(id + floor(tint_key.xz));
	float office = hash(floor(id / vec2(4.0, 3.0)) + floor(tint_key.zx));
	float lit = step(0.70 - office * 0.38, room) * smoothstep(0.12, 0.38, office);
	vec3 hue = mix(window_blue.rgb, window_lilac.rgb, step(0.60, office));
	hue = mix(hue, window_warm.rgb, step(0.82, office) * step(0.73, room));
	color = mix(color, hue, mask * lit * (0.46 + 0.42 * room) * (1.0 - abs(face.y)));
	float atmosphere = smoothstep(36.0, 50.0, length(tint_key.xz - dock_center));
	ALBEDO = mix(color, distant_air.rgb, atmosphere * 0.50);
}
