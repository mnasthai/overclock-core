shader_type spatial;
render_mode diffuse_lambert, specular_disabled;

uniform vec2 grid_size;
uniform float cell_size;
uniform bool deck_skirt = false;
uniform vec4 body : source_color = vec4(0.26, 0.317, 0.428, 1.0);
uniform vec4 cap : source_color = vec4(0.50, 0.55, 0.642, 1.0);
uniform vec4 recess : source_color = vec4(0.118, 0.144, 0.226, 1.0);
uniform vec4 light_strip : source_color = vec4(0.40, 0.726, 0.765, 1.0);
uniform vec4 amber : source_color = vec4(0.78, 0.525, 0.306, 1.0);
uniform vec4 alarm : source_color = vec4(0.99, 0.228, 0.233, 1.0);

varying vec3 local;
varying vec2 rest;
varying vec3 face;
varying flat int edge_mask;
varying flat float warning;

void vertex() {
	local = VERTEX;
	face = NORMAL;
	vec2 cell = round(INSTANCE_CUSTOM.rg * max(grid_size - 1.0, vec2(1.0)));
	rest = (cell + 0.5) * cell_size + VERTEX.xz;
	edge_mask = int(round(INSTANCE_CUSTOM.b * 15.0));
	warning = COLOR.r;
}

float band(float d, float half_width, float aa) {
	return 1.0 - smoothstep(half_width - aa, half_width + aa, abs(d));
}

void fragment() {
	float axis = abs(face.x) > abs(face.z) ? rest.y : rest.x;
	float aa = max(0.006, min(0.07, max(length(fwidth(rest)), fwidth(local.y)) * 0.45));
	vec3 paint;
	if (deck_skirt) {
		// Large, jointed fascia under the deck; the high-visibility safety paint lives above it.
		float panel_x = abs(mod(axis + 0.3, 2.7) - 1.35);
		float seam = band(panel_x - 1.33, 0.03, aa);
		float ribs = band(mod(axis, 0.32) - 0.16, 0.038, aa) * band(local.y - 0.18, 0.22, aa);
		paint = mix(recess.rgb, body.rgb, 0.35 + 0.16 * step(0.42, abs(local.y)));
		paint = mix(paint, recess.rgb * 0.50, max(seam, ribs));
		paint = mix(paint, cap.rgb, 0.31 * band(local.y - 0.72, 0.032, aa));
		float running_light = band(local.y - 0.54, 0.028, aa) * band(panel_x - 0.87, 0.24, aa);
		paint = mix(paint, light_strip.rgb, running_light * 0.65);
	} else if (face.y > 0.9) {
		vec2 lo = local.xz + cell_size * 0.5;
		vec2 hi = cell_size * 0.5 - local.xz;
		float edge = 9.0;
		if ((edge_mask & 1) != 0) { edge = min(edge, lo.x); }
		if ((edge_mask & 2) != 0) { edge = min(edge, hi.x); }
		if ((edge_mask & 4) != 0) { edge = min(edge, lo.y); }
		if ((edge_mask & 8) != 0) { edge = min(edge, hi.y); }
		float cut = band(mod(rest.x + rest.y * 0.28, 1.30) - 0.65, 0.025, aa);
		float rim = band(edge - cell_size * 0.23, 0.017, aa);
		paint = mix(cap.rgb, body.rgb, max(cut * 0.75, rim * 0.65));
	} else {
		float plating = band(local.y + 0.02, 0.265, aa);
		float recess_line = band(local.y - 0.36, 0.052, aa);
		float lamp = recess_line * band(mod(axis, 0.98) - 0.49, 0.21, aa);
		paint = mix(recess.rgb, body.rgb, 0.42 + 0.58 * plating);
		paint = mix(paint, recess.rgb * 0.80, recess_line);
		paint = mix(paint, light_strip.rgb, lamp);
		float clips = band(mod(axis + local.y * 0.32, 1.30) - 0.65, 0.060, aa) * band(local.y + 0.22, 0.11, aa);
		paint = mix(paint, amber.rgb, clips * 0.71);
		paint = mix(paint, cap.rgb, 0.77 * smoothstep(0.1, 0.6, face.y));
	}
	ALBEDO = mix(paint, alarm.rgb, warning * (deck_skirt ? 0.62 : 0.85));
	ROUGHNESS = 1.0;
}
