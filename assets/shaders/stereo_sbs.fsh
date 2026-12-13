// Side by side stereo, useful for old 3D TVs.
//
// NOTE: Will only be compiled for Vulkan so doesn't follow all the usual conventions.

uniform sampler2DArray sampler0;
varying vec2 v_texcoord0;

uniform vec4 u_setting;
// The picture's rect in the texture: (u0, v0, u1, v1). Only 0..1 when the framebuffer is 480x272.
uniform vec4 u_uvRange;

void main() {
	// Where this pixel is across the picture, 0..1. Splitting the raw texture coordinate at 0.5
	// puts the right eye's half in the wrong place whenever the framebuffer is wider than the 480
	// the display shows, and sampling 0..1 from there draws the framebuffer's margin into the eye.
	vec2 range = u_uvRange.zw - u_uvRange.xy;
	vec2 uv = (v_texcoord0 - u_uvRange.xy) / range;
	if (uv.x < 0.5) {
	  vec2 inEye = vec2(uv.x * 2.0, uv.y);
	  gl_FragColor.rgb = texture(sampler0, vec3(u_uvRange.xy + inEye * range, 0.0)).xyz;
	} else {
	  vec2 inEye = vec2((uv.x - 0.5) * 2.0, uv.y);
	  gl_FragColor.rgb = texture(sampler0, vec3(u_uvRange.xy + inEye * range, 1.0)).xyz;
	}

	gl_FragColor.a = 1.0;
}