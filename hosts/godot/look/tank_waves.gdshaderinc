uniform float seconds;
uniform float agitation;

// Derivatives of four crossing waves in tank-local metres.
vec2 slope(vec2 p) {
    vec2 a = vec2(51.0, 28.0);
    vec2 b = vec2(-34.0, 73.0);
    vec2 c = vec2(109.0, -41.0);
    vec2 d = vec2(15.0, 132.0);
    return (a * 0.00064 * cos(dot(p,a) + seconds * 1.46)
          + b * 0.00046 * cos(dot(p,b) - seconds * 1.93)
          + c * 0.00029 * cos(dot(p,c) + seconds * 2.72)
          + d * 0.00022 * cos(dot(p,d) - seconds * 2.23)) * (0.62 + agitation);
}
