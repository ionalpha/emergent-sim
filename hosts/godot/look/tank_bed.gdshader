shader_type spatial;
#include "res://look/tank_waves.gdshaderinc"
uniform float depth_m;

varying vec3 pos;


void vertex() {
    pos = VERTEX;
}

vec2 landing(vec2 p, vec3 sunlight) {
    vec2 grad = slope(p);
    vec3 ray = refract(-sunlight, normalize(vec3(-grad.x, 1.0, -grad.y)), 0.75);
    return p + ray.xz * depth_m / max(0.1, -ray.y);
}

void fragment() {
    ALBEDO = vec3(0.18, 0.235, 0.215);
    ROUGHNESS = 0.65;
}

void light() {
    vec3 sunlight = (INV_VIEW_MATRIX * vec4(LIGHT, 0.0)).xyz;
    // Invert the flat surface ray, then estimate the change in area of a small ray bundle.
    vec3 ray = refract(-sunlight, vec3(0.0, 1.0, 0.0), 0.75);
    vec2 p = pos.xz - ray.xz * depth_m / max(0.1, -ray.y);
    vec2 hit = landing(p, sunlight);
    vec2 dx = (landing(p + vec2(0.002, 0.0), sunlight) - hit) / 0.002;
    vec2 dz = (landing(p + vec2(0.0, 0.002), sunlight) - hit) / 0.002;
    float area = abs(dx.x * dz.y - dx.y * dz.x);
    vec2 margin = vec2(0.234, 0.119) - abs(p);
    float inside = smoothstep(0.0, 0.018, min(margin.x, margin.y));
    float focus = mix(1.0, clamp(1.0 / max(area, 0.36), 0.55, 2.6), inside);
    float gain = focus;
    DIFFUSE_LIGHT += gain * LIGHT_COLOR * ATTENUATION * max(0.0, dot(NORMAL, LIGHT)) / PI;
}
