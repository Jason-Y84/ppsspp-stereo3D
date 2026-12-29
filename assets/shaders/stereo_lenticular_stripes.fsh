// Moire test for the lenticular panel: black and white stripes at nearly the lens pitch. A working lens array
// turns a near-pitch stripe pattern into broad bands across the screen that slide as the head moves; a lens
// whose lenses run the other way leaves it a plain stripe pattern.
// At exactly the lens pitch the panel goes one flat tone, which is what measures the pitch, and with the pitch
// right a wrong slant brings the bands back, so the same flat tone measures the slant.
// u_setting.w = 0 stripes along x, 1 stripes along y.
uniform vec4 u_setting;
uniform vec4 u_uvRange;
uniform vec2 u_pixelDelta;
varying vec2 v_texcoord0;

void main() {
	vec2 range = u_uvRange.zw - u_uvRange.xy;
	vec2 uv = (v_texcoord0 - u_uvRange.xy) / range;
	vec2 pictureSize = 1.0 / u_pixelDelta;
	vec2 panel = vec2(uv.x * pictureSize.x - 0.5,
		(pictureSize.x * 0.75 - pictureSize.y) * 0.5 + uv.y * pictureSize.y - 0.5);

	float pos = u_setting.w > 0.5 ? panel.y : panel.x;
	float phase = mod(pos - u_setting.z - u_setting.y * panel.y, u_setting.x);
	float on = 1.0 - step(u_setting.x * 0.5, phase);

	gl_FragColor.rgb = vec3(on);
	gl_FragColor.a = 1.0;
}
