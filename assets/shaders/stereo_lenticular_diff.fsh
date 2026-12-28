// Temporary: shows how much the two eye images differ. A black picture means the weaver is being handed the
// same eye twice, which no lens can turn into stereo; structure means the pair is real and the weave
// geometry or the phase is what is wrong.
uniform sampler2DArray sampler0;
varying vec2 v_texcoord0;

void main() {
	vec3 left = texture(sampler0, vec3(v_texcoord0, 0.0)).rgb;
	vec3 right = texture(sampler0, vec3(v_texcoord0, 1.0)).rgb;
	gl_FragColor.rgb = clamp(abs(left - right) * 4.0, vec3(0.0), vec3(1.0));
	gl_FragColor.a = 1.0;
}
