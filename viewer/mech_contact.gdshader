shader_type spatial;
render_mode unshaded, cull_disabled, depth_draw_never, shadows_disabled;

uniform float radius = 0.68;
uniform float lift = 0.0;
uniform bool quadruped = false;
uniform vec4 ink : source_color = vec4(0.08, 0.08, 0.18, 1.0);
varying vec2 contact_plane;
void vertex() {
	contact_plane = VERTEX.xz / radius;
}
void fragment() {
	float broad = 1.0 - smoothstep(0.17, 1.0, length(contact_plane));
	vec2 pad = vec2(abs(contact_plane.x), quadruped ? abs(contact_plane.y) : contact_plane.y);
	pad -= quadruped ? vec2(0.57, 0.48) : vec2(0.35, -0.05);
	float contact = 1.0 - smoothstep(0.05, 0.46, length(pad * vec2(1.24, 0.76)));
	ALBEDO = ink.rgb;
	ALPHA = (0.25 * broad + 0.45 * contact * (1.0 - lift)) * (1.0 - 0.78 * lift);
}
