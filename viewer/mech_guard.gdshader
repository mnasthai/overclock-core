shader_type spatial;
render_mode unshaded, cull_disabled, depth_draw_never, shadows_disabled;

uniform float strength = 1.0;
uniform vec4 shield_color : source_color = vec4(0.18, 0.83, 0.98, 1.0);
varying vec3 shell_position;

void vertex() {
	shell_position = VERTEX;
}

// Distance to the edge of the nearest point-up hexagon.
float hex_edge(vec2 p) {
	vec2 period = vec2(1.0, 1.73205);
	vec2 a = mod(p, period) - 0.5 * period;
	vec2 b = mod(p + 0.5 * period, period) - 0.5 * period;
	vec2 cell = abs(dot(a, a) < dot(b, b) ? a : b);
	return 0.5 - max(cell.x, dot(cell, vec2(0.5, 0.866025)));
}

void fragment() {
	float azimuth = atan(shell_position.x, -shell_position.z);
	float elevation = atan(shell_position.y, length(shell_position.xz));
	// Guard covers the 120-degree forward sector in the combat rules.
	vec2 border = vec2(1.0472 - abs(azimuth), min(elevation + 0.70, 0.87 - elevation));
	if (min(border.x, border.y) < 0.0) {
		discard;
	}
	float cell = hex_edge(vec2(azimuth, elevation) * 3.55);
	float line = 1.0 - smoothstep(0.015, 0.027 + min(fwidth(cell), 0.070), cell);
	float trim = 1.0 - smoothstep(0.014, 0.036, min(border.x, border.y));
	ALBEDO = mix(shield_color.rgb, vec3(0.85, 1.0, 1.0), max(trim * 0.76, line * 0.24));
	ALPHA = strength * (0.065 + max(0.90 * trim, 0.47 * line));
}
