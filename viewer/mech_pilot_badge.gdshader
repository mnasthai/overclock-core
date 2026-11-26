shader_type spatial;
render_mode unshaded, blend_mix, cull_disabled, depth_draw_never, shadows_disabled;

uniform sampler2D portrait : source_color, filter_linear_mipmap_anisotropic, repeat_disable;
uniform float diameter = 1.7;
uniform float opacity : hint_range(0.0, 1.0) = 0.52;
varying vec2 face_uv;
varying float floor_fade;

void vertex() {
	// Keep the drawing on the deck and upright on screen, including through a dash or a victory orbit.
	vec3 right = vec3(INV_VIEW_MATRIX[0].x, 0.0, INV_VIEW_MATRIX[0].z);
	right = normalize(right);
	vec3 near_axis = cross(right, vec3(0.0, 1.0, 0.0));
	float elevation = abs(INV_VIEW_MATRIX[2].y);
	float stretch = 1.0 / clamp(elevation, 0.56, 1.0);
	vec3 origin = MODEL_MATRIX[3].xyz;
	vec4 center = PROJECTION_MATRIX * VIEW_MATRIX * vec4(origin, 1.0);
	vec4 edge = PROJECTION_MATRIX * VIEW_MATRIX * vec4(origin + right * diameter, 1.0);
	float projected = abs(edge.x / edge.w - center.x / center.w) * 0.5 * VIEWPORT_SIZE.x / VIEWPORT_SIZE.y;
	// At the low victory angle a fixed world-size portrait would fill the foreground.
	float size = diameter * min(1.0, 0.112 / max(projected, 0.001));
	vec3 ground = origin + size * (right * VERTEX.x + near_axis * (VERTEX.z * stretch + 0.60));
	POSITION = PROJECTION_MATRIX * VIEW_MATRIX * vec4(ground, 1.0);
	face_uv = VERTEX.xz + vec2(0.5);
	floor_fade = mix(0.52, 1.0, smoothstep(0.20, 0.62, elevation));
}

void fragment() {
	vec4 face = texture(portrait, face_uv);
	ALBEDO = face.rgb;
	ALPHA = face.a * opacity * floor_fade;
}
