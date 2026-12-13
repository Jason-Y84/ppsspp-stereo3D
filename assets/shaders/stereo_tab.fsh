// Top-and-bottom stereo, for 3D TVs that expect that layout.
//
// NOTE: Will only be compiled for Vulkan so doesn't follow all the usual conventions.

uniform sampler2DArray sampler0;
varying vec2 v_texcoord0;

uniform vec4 u_setting;
// The texture rect the quad covers. Only 0..1 when the framebuffer is exactly 480x272.
uniform vec4 u_uvRange;

void main() {
	// See stereo_sbs.fsh: split at 0.5 of the picture, not of the raw texture coordinate.
	vec2 uv = (v_texcoord0 - u_uvRange.xy) / (u_uvRange.zw - u_uvRange.xy);
	if (uv.y < 0.5) {
	  gl_FragColor.rgb = texture(sampler0, vec3(uv.x, uv.y * 2.0, 0.0)).xyz;
	} else {
	  gl_FragColor.rgb = texture(sampler0, vec3(uv.x, (uv.y - 0.5) * 2.0, 1.0)).xyz;
	}

	gl_FragColor.a = 1.0;
}