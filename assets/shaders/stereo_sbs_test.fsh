// Test pattern for the side-by-side layout: the left half red and the right half blue, whatever the game
// draws. An external weaver then gets a pair whose two halves are known exactly, so the weave it applies
// can be read back from a screenshot and compared with ours.

uniform vec4 u_uvRange;
varying vec2 v_texcoord0;

void main() {
	vec2 range = u_uvRange.zw - u_uvRange.xy;
	vec2 uv = (v_texcoord0 - u_uvRange.xy) / range;
	float fromLeft = step(uv.x, 0.5);
	gl_FragColor.rgb = mix(vec3(0.0, 0.0, 1.0), vec3(1.0, 0.0, 0.0), fromLeft);
	gl_FragColor.a = 1.0;
}
