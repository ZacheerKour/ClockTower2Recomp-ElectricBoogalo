// Lifts the dark rooms a little and deepens the colours. Black and white stay where they are.
void main() {
    vec3 c = pow(texture(u_tex, v_uv).rgb, vec3(0.82));
    c = mix(vec3(dot(c, vec3(0.2126, 0.7152, 0.0722))), c, 1.25);
    o = vec4(clamp(c, 0.0, 1.0), 1.0);
}
