// Side by side stereo, useful for old 3D TVs.
//
// NOTE: Will only be compiled for Vulkan so doesn't follow all the usual conventions.

uniform sampler2DArray sampler0;
varying vec2 v_texcoord0;

uniform vec4 u_setting;
// The texture rect the quad covers. Only 0..1 when the framebuffer is exactly 480x272.
uniform vec4 u_uvRange;

void main() {
	// Map the quad's coordinates to 0..1 across the picture. Splitting at 0.5 of the raw texture
	// coordinate puts the right eye's half in the wrong place whenever the framebuffer is wider
	// than the 480 the display shows, which shows up as the whole right eye shifted sideways.
	vec2 uv = (v_texcoord0 - u_uvRange.xy) / (u_uvRange.zw - u_uvRange.xy);
	if (uv.x < 0.5) {
	  gl_FragColor.rgb = texture(sampler0, vec3(uv.x * 2.0, uv.y, 0.0)).xyz;
	} else {
	  gl_FragColor.rgb = texture(sampler0, vec3((uv.x - 0.5) * 2.0, uv.y, 1.0)).xyz;
	}

	gl_FragColor.a = 1.0;
}