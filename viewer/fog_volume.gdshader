shader_type spatial;
render_mode unshaded, cull_disabled, depth_draw_never, blend_mix;

// Cyber ECM interference fog volume: layered hovering digital haze + holographic perimeter curtains.
// Driven solely by deterministic sim_time so replays render identically frame-for-frame.
uniform float sim_time = 0.0;
uniform vec4 fog_tint : source_color = vec4(0.32, 0.16, 0.68, 1.0);
uniform vec4 fog_hot : source_color = vec4(0.66, 0.34, 0.98, 1.0);
uniform vec4 fog_cyan : source_color = vec4(0.28, 0.78, 0.98, 1.0);

varying vec3 world_pos;
varying float layer_kind; // 0.0 = hovering canopy sheet, 1.0 = vertical perimeter curtain
varying float layer_weight;
varying float alert_fade;

float hash21(vec2 p) {
	p = fract(p * vec2(123.34, 456.21));
	p += dot(p, p + 45.32);
	return fract(p.x * p.y);
}

float vnoise(vec2 p) {
	vec2 i = floor(p);
	vec2 f = fract(p);
	vec2 u = f * f * (3.0 - 2.0 * f);
	float a = hash21(i);
	float b = hash21(i + vec2(1.0, 0.0));
	float c = hash21(i + vec2(0.0, 1.0));
	float d = hash21(i + vec2(1.0, 1.0));
	return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

void vertex() {
	world_pos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	layer_kind = INSTANCE_CUSTOM.r;
	layer_weight = INSTANCE_CUSTOM.g;
	alert_fade = 1.0 - COLOR.r * 0.65;
}

void fragment() {
	if (layer_kind > 0.5) {
		// Vertical holographic ECM curtain along fog perimeter (UV.y: 0=top, 1=bottom)
		float h = clamp(1.0 - UV.y, 0.0, 1.0); // 0 at ground, 1 at top edge
		float base_glow = pow(1.0 - h, 1.65);
		float scan = 0.5 + 0.5 * sin(h * 26.0 - sim_time * 5.2 + (world_pos.x + world_pos.z) * 1.3);
		float data_col = step(0.72, vnoise(vec2((world_pos.x + world_pos.z) * 3.2, floor(sim_time * 3.0) * 0.7)));
		float top_line = smoothstep(0.86, 0.97, h) * (1.0 - smoothstep(0.97, 1.0, h));
		float bot_line = 1.0 - smoothstep(0.0, 0.14, h);
		vec3 col = mix(fog_tint.rgb, fog_hot.rgb, scan * 0.40 + bot_line * 0.50);
		col = mix(col, fog_cyan.rgb, data_col * 0.28 * (1.0 - h));
		float alpha = (base_glow * (0.24 + 0.12 * scan) + top_line * 0.22 + bot_line * 0.36) * alert_fade;
		ALBEDO = col;
		ALPHA = clamp(alpha, 0.0, 0.62);
	} else {
		// Hovering semi-transparent cyber fog canopy: soft drifting clouds + subtle glitch flecks
		vec2 p1 = world_pos.xz * 0.48 + vec2(sim_time * 0.20, -sim_time * 0.15);
		vec2 p2 = world_pos.xz * 1.05 + vec2(-sim_time * 0.26, sim_time * 0.18);
		float wisp = vnoise(p1) * 0.65 + vnoise(p2) * 0.35;
		float scanline = 0.5 + 0.5 * sin((world_pos.x * 0.6 + world_pos.z) * 7.5 - sim_time * 3.4);
		vec2 pixel_id = floor(world_pos.xz * 2.8);
		float speck = step(0.92, hash21(pixel_id + floor(sim_time * 2.5) * 0.13));
		vec3 col = mix(fog_tint.rgb * 0.78, fog_hot.rgb, smoothstep(0.34, 0.84, wisp) * 0.58 + speck * 0.42);
		col = mix(col, fog_cyan.rgb, speck * 0.38);
		float alpha = (0.10 + 0.16 * smoothstep(0.28, 0.84, wisp) + 0.03 * scanline + 0.09 * speck) * layer_weight * alert_fade;
		ALBEDO = col;
		ALPHA = clamp(alpha, 0.0, 0.36);
	}
}
