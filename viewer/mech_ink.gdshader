shader_type spatial;
render_mode cull_front, unshaded, shadows_disabled;

uniform vec4 ink : source_color = vec4(0.074, 0.071, 0.14, 1.0);
uniform float weight = 1.0;

void vertex() {
	vec4 point = MODELVIEW_MATRIX * vec4(VERTEX, 1.0);
	vec3 normal_view = normalize(MODELVIEW_NORMAL_MATRIX * NORMAL);
	vec4 clip = PROJECTION_MATRIX * point;
	vec4 tip = PROJECTION_MATRIX * vec4(point.xyz + normal_view * 0.04, 1.0);
	vec2 offset_px = (tip.xy / tip.w - clip.xy / clip.w) * VIEWPORT_SIZE * 0.5;
	float length_px = length(offset_px);
	// Cap the stroke in screen space for a close-up and in world space for distant weapon details.
	float width_px = min(length_px, weight * VIEWPORT_SIZE.y / 720.0);
	clip.xy += offset_px / max(length_px, 0.0001) * (2.0 * width_px / VIEWPORT_SIZE) * clip.w;
	// Back-face ink must sit behind the front face even at glancing angles and shared bevels.
	vec4 behind = PROJECTION_MATRIX * vec4(point.xyz - vec3(0.0, 0.0, 0.016), 1.0);
	clip.z = behind.z / behind.w * clip.w;
	POSITION = clip;
}

void fragment() {
	ALBEDO = ink.rgb;
}
