// Naked-eye lenticular panel: one picture holds both eyes, woven per subpixel along x.
// Left eye on layer 0, right eye on layer 1, as the other stereo shaders take them.
//
// The lens array shows each eye one pixel column per lens and the columns in between stay black. Lighting
// the whole half of the lens instead (2 x 1.9 px of a 3.79 px lens) puts the left eye's picture in columns
// the right eye looks through and the other way round, so each eye sees both pictures on top of each other
// and the depth is gone. The width and the separation below are what the panel's own weave image
// (stereo-Lenticular/reference-weave-2048x1536.png) shows: each eye on for 1 px of the 3.79 px lens, the
// right eye's column 0.9 px after the left eye's, and 47% of the panel's pixels black.

uniform sampler2DArray sampler0;
varying vec2 v_texcoord0;

uniform vec4 u_setting;     // x: lens pitch in px, y: slant per row in px, z: phase in px, w: eye shift in px
uniform vec4 u_uvRange;
uniform vec2 u_pixelDelta;

const float EYE_WIDTH = 1.0;      // px of the lens each eye is shown
const float EYE_RUN = 0.9;        // px the right eye's column starts after the left eye's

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
	// Each channel sits a third of a pixel further right, so where one eye's column begins and ends falls
	// inside a pixel for two subpixels of the six.
	vec3 across = mod(panel.x - phi + vec3(0.0, 1.0, 2.0) * (1.0 / 3.0), u_setting.x);
	vec3 onLeft = vec3(1.0, 1.0, 1.0) - step(vec3(EYE_WIDTH, EYE_WIDTH, EYE_WIDTH), across);
	vec3 onRight = step(vec3(EYE_WIDTH, EYE_WIDTH, EYE_WIDTH), across) *
		(vec3(1.0, 1.0, 1.0) - step(vec3(EYE_WIDTH + EYE_RUN, EYE_WIDTH + EYE_RUN, EYE_WIDTH + EYE_RUN), across));

	gl_FragColor.rgb = left * onLeft + right * onRight;
	gl_FragColor.a = 1.0;
}
