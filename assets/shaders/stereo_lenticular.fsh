// Naked-eye lenticular panel: one picture holds both eyes, woven along x.
// Left eye on layer 0, right eye on layer 1, as the other stereo shaders take them.
//
// The lens shows each eye half of the lens period: 2 px of 4 px to the left eye, the other 2 px to the right.
// Anything narrower leaves the rest of the period black, and the band an eye actually receives is about two
// pixels wide, so a narrower pair of columns still lands the other eye's picture in the same band (which reads
// as both pictures on top of each other) - with the whole half lit, what an eye receives is one picture.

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
	// slant lines up with the lens array rather than with the picture. Half a pixel takes the sample
	// at the pixel's centre back to the pixel's index, which is what the pitch and phase are fitted in.
	vec2 range = u_uvRange.zw - u_uvRange.xy;
	vec2 uv = (v_texcoord0 - u_uvRange.xy) / range;
	vec2 pictureSize = 1.0 / u_pixelDelta;
	float panelWidth = pictureSize.x;
	float panelHeight = panelWidth * (3.0 / 4.0);
	vec2 panel = vec2(uv.x * panelWidth - 0.5, (panelHeight - pictureSize.y) * 0.5 + uv.y * pictureSize.y - 0.5);

	float phi = u_setting.z + u_setting.y * panel.y + u_setting.w;
	float phase = mod(panel.x - phi, u_setting.x);
	float onLeft = 1.0 - step(u_setting.x * 0.5, phase);

	gl_FragColor.rgb = mix(right, left, onLeft);
	gl_FragColor.a = 1.0;
}
