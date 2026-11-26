shader_type spatial;
render_mode unshaded, cull_disabled, depth_draw_never, blend_add;

// Cryo-focus cooling node 3D holographic aura: rising cooling waves, vertical mist & bright core ring.
uniform float sim_time = 0.0;
uniform vec4 cryo_main : source_color = vec4(0.14, 0.90, 1.0, 1.0);
uniform vec4 cryo_white : source_color = vec4(0.80, 0.99, 1.0, 1.0);

varying vec3 world_pos;
varying float kind; // 0 = rising perimeter wall, 1 = rotating holo ring / core pad

float hash21(vec2 p) {
	p = fract(p * vec2(234.34, 435.345));
	p += dot(p, p + 34.23);
	return fract(p.x * p.y);
}

void vertex() {
	world_pos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	kind = INSTANCE_CUSTOM.r;
}

void fragment() {
	float fade = 1.0 - COLOR.r * 0.85;
	if (kind > 0.5) {
		// Floating glowing cryo ring / cross hologram above cooling deck
		float pulse = 0.72 + 0.28 * sin(sim_time * 4.8);
		ALBEDO = mix(cryo_main.rgb, cryo_white.rgb, 0.45 * pulse);
		ALPHA = clamp(0.68 * pulse * fade, 0.0, 0.88);
	} else {
		// Vertical rising cooling field around focus node (UV.y: 0=top, 1=bottom)
		float h = clamp(1.0 - UV.y, 0.0, 1.0);
		float rise_band = smoothstep(0.18, 0.0, abs(fract(h * 2.2 - sim_time * 0.95) - 0.5));
		// Rising deterministic cryo-spark columns
		float u_cell = floor(UV.x * 16.0);
		float phase = hash21(vec2(u_cell, 7.1));
		float spark_y = fract(h * 1.4 - sim_time * (0.55 + 0.45 * phase) + phase);
		float spark = smoothstep(0.12, 0.0, abs(spark_y - 0.5)) * step(0.45, hash21(vec2(u_cell, floor(sim_time * 1.5 + phase * 10.0))));
		float base = pow(1.0 - h, 1.75) * 0.48;
		float bot_edge = (1.0 - smoothstep(0.0, 0.12, h)) * 0.55;
		float alpha = (base + rise_band * (1.0 - h) * 0.32 + spark * (1.0 - h * 0.6) * 0.55 + bot_edge) * fade;
		ALBEDO = mix(cryo_main.rgb, cryo_white.rgb, clamp(bot_edge + spark * 0.7 + rise_band * 0.35, 0.0, 1.0));
		ALPHA = clamp(alpha, 0.0, 0.82);
	}
}
