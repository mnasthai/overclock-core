shader_type spatial;
render_mode unshaded;

// Pigments are art-directed separately so that even an orange shell reflects the night sky in shadow.
uniform vec4 lit_paint : source_color;
uniform vec4 half_paint : source_color;
uniform vec4 shade_paint : source_color;
uniform vec4 edge_paint : source_color;
uniform float lacquer;
uniform vec3 signals = vec3(0.0); // contact flash, QB rim, ACS overload
uniform vec3 print_axis = vec3(0.0);
uniform vec4 stencil_ink : source_color = vec4(0.89, 0.87, 0.80, 1.0);
varying vec3 world_normal;
varying float registration;

void vertex() {
	world_normal = MODEL_NORMAL_MATRIX * NORMAL;
	registration = dot(VERTEX, print_axis);
}

void fragment() {
	vec3 n = normalize(world_normal);
	float key = dot(n, vec3(-0.344, 0.788, 0.510));
	float aa = clamp(fwidth(key) * 0.55, 0.015, 0.08);
	vec3 paint = mix(shade_paint.rgb, half_paint.rgb, smoothstep(-0.16 - aa, -0.16 + aa, key));
	paint = mix(paint, lit_paint.rgb, smoothstep(0.48 - aa, 0.48 + aa, key));
	// Wing-tip recognition flash and booster pressure bands use the part's own paint coordinates.
	if (dot(print_axis, print_axis) > 0.5) {
		float seam_aa = clamp(fwidth(registration) * 0.60, 0.001, 0.018);
		float seam = smoothstep(0.115 - seam_aa, 0.115 + seam_aa, registration) -
				smoothstep(0.151 - seam_aa, 0.151 + seam_aa, registration);
		float flash = smoothstep(0.163 - seam_aa, 0.163 + seam_aa, registration) -
				smoothstep(0.252 - seam_aa, 0.252 + seam_aa, registration);
		vec3 enamel = mix(mix(shade_paint.rgb, stencil_ink.rgb, 0.49), stencil_ink.rgb, smoothstep(-0.12, 0.48, key));
		paint = mix(mix(paint, shade_paint.rgb * 0.53, seam), enamel, flash);
	}

	vec3 view_world = normalize((INV_VIEW_MATRIX * vec4(VIEW, 0.0)).xyz);
	vec3 half_angle = normalize(view_world + normalize(vec3(-0.46, 0.86, 0.23)));
	float spec = smoothstep(0.956, 0.974, dot(n, half_angle)) * lacquer;
	float rim = 1.0 - clamp(dot(n, view_world), 0.0, 1.0);
	float back_rim = smoothstep(0.67, 0.86, rim) * smoothstep(-0.05, 0.52, dot(n, vec3(0.78, 0.26, -0.56)));
	paint = mix(paint, edge_paint.rgb, max(spec, 0.66 * back_rim));

	paint = mix(paint, vec3(1.0, 0.21, 0.21), signals.z * (0.10 + 0.46 * rim));
	paint = mix(paint, vec3(0.70, 1.0, 1.0), signals.y * smoothstep(0.45, 0.82, rim));
	ALBEDO = mix(paint, vec3(1.0, 0.968, 0.92), signals.x * 0.86);
}
