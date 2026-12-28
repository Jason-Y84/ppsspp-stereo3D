// Test pattern for the lenticular weave: the left eye is pure red and the right eye pure blue, whatever
// the game draws, so a screenshot can be compared with the panel's own weave image without the game's
// content in the way. The weave itself is the same as stereo_lenticular.fsh, so what this shows is what
// that one does.

uniform vec4 u_setting;     // x: lens pitch in px, y: slant per row in px, z: phase in px, w: eye shift in px
uniform vec4 u_uvRange;
uniform vec2 u_pixelDelta;
varying vec2 v_texcoord0;

void main() {
	vec2 range = u_uvRange.zw - u_uvRange.xy;
	vec2 uv = (v_texcoord0 - u_uvRange.xy) / range;
	vec2 pictureSize = 1.0 / u_pixelDelta;
	float panelWidth = pictureSize.x;
	float panelHeight = panelWidth * (3.0 / 4.0);
	vec2 panel = vec2(uv.x * panelWidth, (panelHeight - pictureSize.y) * 0.5 + uv.y * pictureSize.y);

	float phi = u_setting.z + u_setting.y * panel.y + u_setting.w;
	float cycle = u_setting.x * 3.0;
	vec3 subpixel = 3.0 * (panel.x - phi) + vec3(0.0, 1.0, 2.0);
	vec3 fromLeft = step(mod(subpixel, cycle), vec3(cycle * 0.5));

	gl_FragColor.rgb = mix(vec3(0.0, 0.0, 1.0), vec3(1.0, 0.0, 0.0), fromLeft);
	gl_FragColor.a = 1.0;
}
