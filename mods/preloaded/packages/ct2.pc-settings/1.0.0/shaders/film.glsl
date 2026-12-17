// Fine grain that changes 24 times a second, and darker corners.
float noise(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }
void main() {
    vec3 c = texture(u_tex, v_uv).rgb;
    float light = dot(c, vec3(0.2126, 0.7152, 0.0722)), step24 = mod(floor(u_time * 24.0), 97.0);
    vec2 grain = floor(v_uv * u_size / max(1.0, floor(u_size.y / 720.0)));     // the same size on every monitor
    c += (noise(grain + step24 * 1.7) - 0.5) * 0.07 * smoothstep(0.0, 0.1, light) * (1.0 - 0.5 * light);
    vec2 d = v_uv - 0.5;
    o = vec4(clamp(c * (1.0 - 0.7 * dot(d, d)), 0.0, 1.0), 1.0);
}
