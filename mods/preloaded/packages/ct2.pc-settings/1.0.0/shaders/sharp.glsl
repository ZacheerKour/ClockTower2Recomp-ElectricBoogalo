// Sharpens where neighbours are alike and leaves hard edges alone, so lines get no halo.
vec3 at(vec2 off) { return texture(u_tex, v_uv + off * u_rcp).rgb; }
void main() {
    vec3 c = at(vec2(0)), n = at(vec2(0, 1)), s = at(vec2(0, -1)), e = at(vec2(1, 0)), w = at(vec2(-1, 0));
    vec3 lo = min(c, min(min(n, s), min(e, w))), hi = max(c, max(max(n, s), max(e, w)));
    vec3 room = sqrt(clamp(min(lo, 1.0 - hi) / max(hi, 1e-4), 0.0, 1.0));
    float k = -0.16 * dot(room, vec3(0.25, 0.5, 0.25));
    o = vec4(clamp((c + (n + s + e + w) * k) / (1.0 + 4.0 * k), 0.0, 1.0), 1.0);
}
