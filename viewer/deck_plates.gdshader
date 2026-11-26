shader_type spatial;
render_mode diffuse_lambert, specular_disabled;

// The paint belongs to the original plate. A falling plate carries its piece
// of every stencil, including the hazard line around the actual map holes.
uniform vec2 grid_size;
uniform float cell_size;
uniform vec4 steel : source_color = vec4(0.155, 0.190, 0.276, 1.0);
uniform vec4 violet_steel : source_color = vec4(0.172, 0.155, 0.253, 1.0);
uniform vec4 seam : source_color = vec4(0.065, 0.073, 0.122, 1.0);
uniform vec4 ink : source_color = vec4(0.349, 0.390, 0.501, 1.0);
uniform vec4 guide : source_color = vec4(0.236, 0.485, 0.540, 1.0);
uniform vec4 amber : source_color = vec4(0.860, 0.606, 0.312, 1.0);
uniform vec4 fog_ink : source_color = vec4(0.48, 0.24, 0.84, 1.0);
uniform vec4 fog_deep : source_color = vec4(0.08, 0.05, 0.16, 1.0);
uniform vec4 focus_core : source_color = vec4(0.16, 0.94, 1.0, 1.0);
uniform vec4 focus_deep : source_color = vec4(0.04, 0.20, 0.28, 1.0);
uniform vec4 alarm : source_color = vec4(0.99, 0.228, 0.233, 1.0);
uniform float sim_time = 0.0;

varying vec2 rest;
varying vec3 local;
varying vec3 face;
varying flat vec4 plate;
varying flat float warning;

void vertex() {
	plate = INSTANCE_CUSTOM;
	local = VERTEX;
	face = NORMAL;
	vec2 cell = round(plate.rg * max(grid_size - 1.0, vec2(1.0)));
	rest = (cell + 0.5) * cell_size + VERTEX.xz;
	warning = COLOR.r;
}

float stroke(float dist, float width, float aa) {
	return 1.0 - smoothstep(width - aa, width + aa, abs(dist));
}

float segment(vec2 p, vec2 a, vec2 b) {
	vec2 ab = b - a;
	return length(p - a - ab * clamp(dot(p - a, ab) / dot(ab, ab), 0.0, 1.0));
}

float rectangle(vec2 p, vec2 half_size, float aa) {
	vec2 q = abs(p) - half_size;
	return 1.0 - smoothstep(-aa, aa, max(q.x, q.y));
}

// Italic, open-stencil deck number. The breaks in the zero survive a
// close shot without turning into a high-contrast UI element in wide shots.
float dock_number(vec2 p, float aa) {
	p.x -= p.y * 0.24;
	vec2 q = abs(p - vec2(-0.26, 0.0));
	float outer = max(max(q.x - 0.28, q.y - 0.37), q.x + q.y - 0.52);
	float inner = max(max(q.x - 0.15, q.y - 0.245), q.x + q.y - 0.314);
	float zero = (1.0 - smoothstep(-aa, aa, outer)) * smoothstep(-aa, aa, inner);
	zero *= smoothstep(0.022 - aa, 0.022 + aa, abs(p.y + 0.085));
	float one = rectangle(p - vec2(0.269, 0.0), vec2(0.068, 0.37), aa);
	one = max(one, rectangle(p - vec2(0.21, -0.295), vec2(0.096, 0.072), aa));
	return max(zero, one);
}

float edge_distance(int mask, vec2 p) {
	vec2 lo = 0.5 * cell_size + p;
	vec2 hi = 0.5 * cell_size - p;
	float d = cell_size * 4.0;
	if ((mask & 1) != 0) { d = min(d, lo.x); }
	if ((mask & 2) != 0) { d = min(d, hi.x); }
	if ((mask & 4) != 0) { d = min(d, lo.y); }
	if ((mask & 8) != 0) { d = min(d, hi.y); }
	return d;
}

void fragment() {
	vec2 p = rest;
	float aa = max(0.004, max(fwidth(p.x), fwidth(p.y)) * 0.52);
	vec2 field = grid_size * cell_size;
	vec2 centered = p - field * 0.5;
	vec2 mirrored = abs(centered);
	// Offset courses of clipped, pressed-steel plates.
	vec2 panel_size = vec2(3.25, 1.95);
	vec2 course = p + vec2(0.57, 0.33);
	course.x += mod(floor(course.y / panel_size.y), 2.0) * 1.23;
	vec2 panel_id = floor(course / panel_size);
	vec2 panel = (fract(course / panel_size) - 0.5) * panel_size;
	vec2 edge = panel_size * 0.5 - abs(panel);
	float gap = min(min(edge.x, edge.y), (edge.x + edge.y - 0.19) * 0.7071);
	float id = mod(panel_id.x + panel_id.y * 2.0, 5.0);
	float flank = smoothstep(-0.055, 0.055, mirrored.y + mirrored.x * 0.38 - field.y * 0.44);
	vec3 paint = mix(steel.rgb, violet_steel.rgb, flank * 0.78) * (0.87 + 0.045 * id);
	paint = mix(seam.rgb, paint, smoothstep(0.014 - aa, 0.029 + aa, gap));
	paint = mix(paint, ink.rgb, 0.22 * stroke(gap - 0.067, 0.011, aa));
	// One pair of small countersunk slots in the shoulder of each panel.
	vec2 latch = panel - vec2(1.27, 0.72);
	float slots = rectangle(latch, vec2(0.088, 0.017), aa);
	slots = max(slots, rectangle(latch - vec2(0.0, 0.073), vec2(0.088, 0.013), aa));
	paint = mix(paint, seam.rgb, slots * 0.85);

	float size_factor = max(0.28, min(1.0, min(field.x / 20.0, field.y / 14.0)));
	vec2 g = mirrored / size_factor;
	float line_aa = aa / size_factor;
	// The two arms of the split transfer rail are printed on the surface.
	float route = min(segment(g, vec2(2.35, 0.26), vec2(4.75, 0.26)),
		segment(g, vec2(4.75, 0.26), vec2(5.34, 0.85)));
	route = min(route, segment(g, vec2(5.34, 0.85), vec2(7.42, 0.85)));
	float rail = stroke(route, 0.026, line_aa);
	float outer = abs(max(g.x, g.y) * 0.54 + length(g) * 0.46 - 2.02);
	float split_ring = stroke(outer, 0.035, line_aa) * smoothstep(0.16, 0.24, min(g.x, g.y));
	paint = mix(paint, guide.rgb, max(rail * 0.61, split_ring * 0.63));
	// Index ticks, a few broad diagonal rank marks and the deck designator.
	vec2 register_p = g - vec2(1.65, 1.55);
	float tick = max(rectangle(register_p, vec2(0.23, 0.018), line_aa),
		rectangle(register_p, vec2(0.019, 0.12), line_aa));
	vec2 arrows = g - vec2(5.38, 1.16);
	arrows.x -= arrows.y * 0.68;
	float chevrons = rectangle(arrows - vec2(0.27, 0.0), vec2(0.29, 0.12), line_aa);
	chevrons *= stroke(mod(arrows.x, 0.235) - 0.112, 0.041, line_aa);
	float dock = dock_number((p - vec2(field.x * 0.19, field.y * 0.17)) / size_factor, line_aa);
	dock = max(dock, dock_number((field - p - vec2(field.x * 0.19, field.y * 0.17)) / size_factor, line_aa));
	paint = mix(paint, ink.rgb, max(max(tick * 0.81, chevrons * 0.68), dock * 0.83));

	int terrain = int(round(plate.a * 255.0));
	vec3 fx_emit = vec3(0.0);
	if ((terrain & 3) == 1) {
		// Interference bay: deep violet bed, animated digital scan louvers, crisp glowing perimeter.
		float fog_edge = edge_distance(terrain >> 2, local.xz);
		float scan_shift = sim_time * 0.35;
		float louver = stroke(mod(p.x * 0.72 + p.y * 0.95 - scan_shift, 0.42) - 0.21, 0.068, aa);
		vec2 cell_id = floor(p * 4.0);
		float glitch = step(0.84, fract(sin(dot(cell_id, vec2(12.9898, 78.233)) + floor(sim_time * 4.0) * 0.37) * 43758.5453));
		float rim = stroke(fog_edge - 0.055, 0.032, aa);
		float inner_rim = stroke(fog_edge - 0.135, 0.014, aa);
		paint = mix(paint, fog_deep.rgb, 0.68);
		paint = mix(paint, fog_ink.rgb, 0.10 + 0.18 * louver + 0.12 * glitch);
		paint = mix(paint, vec3(0.76, 0.48, 1.0), max(rim * 0.90, inner_rim * 0.42));
		fx_emit += fog_ink.rgb * (0.06 + 0.11 * louver + 0.14 * glitch + 0.52 * rim);
	} else if ((terrain & 3) == 2) {
		// Cryo-focus cooling core: dark recessed radiator deck with bright pulsing cyan vents & rim.
		float node_edge = edge_distance(terrain >> 2, local.xz);
		float pulse = 0.78 + 0.22 * sin(sim_time * 4.2 - length(p - field * 0.5) * 1.4);
		float vents = stroke(mod(p.x + p.y * 0.65, 0.135) - 0.0675, 0.028, aa);
		float cross_bar = stroke(mod(p.x - p.y * 0.65, 0.38) - 0.19, 0.022, aa);
		float rim = stroke(node_edge - 0.06, 0.038, aa);
		float inner_glow = 1.0 - smoothstep(0.0, 0.24, node_edge);
		paint = mix(paint, focus_deep.rgb, 0.78);
		paint = mix(paint, focus_core.rgb, clamp(0.24 + 0.44 * vents + 0.20 * cross_bar + 0.25 * inner_glow, 0.0, 1.0));
		paint = mix(paint, vec3(0.76, 0.99, 1.0), rim);
		fx_emit += focus_core.rgb * ((0.38 + 0.52 * vents + 0.35 * inner_glow) * pulse + 0.95 * rim);
	}
	float hazard_d = edge_distance(int(round(plate.b * 15.0)), local.xz);
	float border = (1.0 - smoothstep(0.30 * cell_size - aa, 0.30 * cell_size + aa, hazard_d));
	paint = mix(paint, seam.rgb, border * 0.94);
	float slash = stroke(mod((p.x - p.y) * 0.83, 0.46) - 0.23, 0.122, aa);
	float warning_paint = border * slash * smoothstep(0.018 - aa, 0.018 + aa, hazard_d);
	paint = mix(paint, amber.rgb, warning_paint * 0.81);
	paint = mix(paint, ink.rgb, stroke(hazard_d - cell_size * 0.39, 0.016, aa) * 0.73);
	paint = mix(seam.rgb, paint, step(0.7, face.y));
	fx_emit *= step(0.7, face.y) * (1.0 - warning * 0.85);
	ALBEDO = mix(paint, alarm.rgb, warning * 0.88);
	EMISSION = fx_emit + alarm.rgb * warning * 0.22;
	ROUGHNESS = 1.0;
}
