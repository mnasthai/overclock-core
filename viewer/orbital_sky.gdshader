shader_type sky;

uniform vec4 zenith : source_color = vec4(0.040, 0.041, 0.084, 1.0);
uniform vec4 dusk : source_color = vec4(0.254, 0.148, 0.288, 1.0);
uniform vec4 sea : source_color = vec4(0.093, 0.096, 0.190, 1.0);
uniform vec4 cloud : source_color = vec4(0.168, 0.147, 0.240, 1.0);
uniform vec4 limb : source_color = vec4(0.479, 0.364, 0.534, 1.0);

float hash(vec2 p) {
	vec3 h = fract(p.xyx * vec3(0.1031, 0.1127, 0.0973));
	h += dot(h, h.zyx + 29.13);
	return fract((h.x + h.y) * h.z);
}

void sky() {
	vec3 dir = EYEDIR;
	float horizon = exp(-abs(dir.y + 0.06) * 3.3);
	vec3 col = mix(zenith.rgb, dusk.rgb, 0.74 * horizon);
	vec2 sky_grid = SKY_COORDS * vec2(318.0, 159.0);
	vec2 star_cell = floor(sky_grid);
	vec2 star_xy = vec2(hash(star_cell + vec2(8.0, 3.0)), hash(star_cell + vec2(41.0, 13.0)));
	float point = 1.0 - smoothstep(0.025, 0.155, length(fract(sky_grid) - mix(vec2(0.19), vec2(0.81), star_xy)));
	col = mix(col, limb.rgb, point * smoothstep(0.90, 0.98, hash(star_cell)) * 0.82);

	// Cel-painted atmospheric limb seen through the gaps in the lower orbital gantry.
	float disk = dot(dir, normalize(vec3(-0.64, -0.46, -0.62)));
	float along = dot(dir, normalize(vec3(0.70, -0.10, -0.64)));
	float across = dot(dir, normalize(vec3(-0.22, 0.90, -0.36)));
	float bands = across * 25.0 + sin(along * 11.0 - across * 4.0) * 1.7 + sin(along * 23.0 + across * 9.0) * 0.48;
	float veil = smoothstep(0.34, 0.53, sin(bands) + 0.31 * sin(along * 16.0 + 0.6));
	vec3 planet = mix(sea.rgb, cloud.rgb, 0.41 * veil + 0.30 * (1.0 - smoothstep(0.70, 0.84, disk)));
	col = mix(col, limb.rgb, 0.32 * smoothstep(0.668, 0.705, disk));
	col = mix(col, planet, smoothstep(0.694, 0.702, disk));
	col = mix(col, limb.rgb, 0.60 * (1.0 - smoothstep(0.001, 0.007, abs(disk - 0.697))));
	COLOR = col;
}
