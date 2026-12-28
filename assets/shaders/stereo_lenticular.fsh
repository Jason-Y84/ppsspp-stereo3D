// Naked-eye lenticular panel: one picture holds both eyes, woven by subpixel along x.
// Left eye on layer 0, right eye on layer 1, as the other stereo shaders take them.

uniform sampler2DArray sampler0;
varying vec2 v_texcoord0;

uniform vec4 u_setting;     // x: lens pitch in px, y: slant per row in px, z: phase in px, w: eye shift in px
uniform vec4 u_uvRange;
uniform vec2 u_pixelDelta;

void main() {
	vec3 left = texture(sampler0, vec3(v_texcoord0, 0.0)).rgb;
	vec3 right = texture(sampler0, vec3(v_texcoord0, 1.0)).rgb;

	// The weave belongs to the panel, so it is placed in panel pixels: x from the left edge of the
	// picture (which is the panel's), y from the panel's top edge. The letterbox is put back so the
	// slant lines up with the lens array rather than with the picture.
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

	gl_FragColor.rgb = mix(right, left, fromLeft);
	gl_FragColor.a = 1.0;
}
