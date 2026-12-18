shader_type spatial;
uniform vec3 oak : source_color;
uniform float wet_height;
uniform float time_s;
uniform float agitation;
uniform float sun_angle;
uniform float sun_strength;
uniform vec2 tank_center;
varying vec3 local;

void vertex() {
    local = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}

void fragment() {
    vec2 p = local.xy;
    float grain = sin(p.x * 590.0 + 3.0 * sin(p.x * 79.0 + sin(p.y * 8.0)) + sin(p.y * 24.0));
    float pore = grain * sin(p.x * 130.0 + p.y * 18.0);
    ALBEDO = oak * (1.0 + 0.08 * grain + 0.055 * pore);
    ROUGHNESS = 0.47 + 0.08 * pore;
    // Two drifting wave slopes concentrate the transmitted light along narrow folds.
    vec2 q = p * vec2(12.0, 17.0) + vec2(sun_angle * 24.0, wet_height * 22.0);
    float t = time_s * 0.64;
    q += 0.36 * sin(q.yx * 1.73 + vec2(t, -t)) + 0.22 * cos(q * 2.31 + t);
    float nearest = 8.0;
    float second = 8.0;
    for (int j = -1; j <= 1; j++) {
        for (int i = -1; i <= 1; i++) {
            vec2 cell = vec2(float(i), float(j));
            vec2 id = floor(q) + cell;
            vec2 seed = mat2(vec2(23.9, 49.1), vec2(73.7, 14.3)) * id;
            vec2 v = cell + 0.5 + 0.38 * sin(seed + t) - fract(q);
            float dist = dot(v, v);
            second = min(second, max(nearest, dist));
            nearest = min(nearest, dist);
        }
    }
    float focus = second - nearest;
    float light = 1.0 - smoothstep(0.0, 0.19 + fwidth(focus), focus);
    vec2 delta = (p - tank_center + vec2(0.065, 0.31)) * vec2(3.7, 4.2);
    float mask = exp(-dot(delta, delta)) * smoothstep(0.0, 0.16, wet_height) * sun_strength;
    EMISSION = vec3(0.58, 0.84, 0.89) * mask * (0.008 + 0.045 * light) * (1.0 + agitation);
}
