shader_type spatial;
render_mode depth_draw_never;
uniform sampler2D film : filter_linear, repeat_disable;
uniform sampler2D scene_color : hint_screen_texture, filter_linear, repeat_disable;
uniform float cabinet_z;
varying vec3 world_pos;
uniform float time_s;

void vertex() {
    world_pos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}
uniform float flow;
uniform vec2 impact;
uniform vec2 patch_size;

void fragment() {
    vec2 p = (UV - impact) * patch_size;
    float grain = sin(p.y * 315.0 + 1.7 * sin(p.x * 39.0)) * sin(64.0 * p.y);
    float mass = texture(film, UV).r;
    float wet = smoothstep(0.055, 0.34, mass + grain * 0.045);
    if (wet < 0.002) { discard; }
    float r = length(p);
    float wave = sin(190.0 * r - time_s * 17.0) * exp(-13.0 * r) * flow;
    NORMAL_MAP = vec3(vec2(0.5) + (p / max(r, 0.001)) * wave * 0.12, 1.0);
    float grazing = pow(1.0 - clamp(dot(NORMAL, VIEW), 0.0, 1.0), 3.0);
    ALBEDO = vec3(0.048, 0.028, 0.016);
    ROUGHNESS = mix(0.38, 0.075, wet) + 0.018 * grain;
    SPECULAR = 0.58;
    float edge = wet * (1.0 - smoothstep(0.3, 0.66, mass));
    float glint = smoothstep(0.1, 0.8, wave);
    // One intersection with the cabinet plane. Fade at screen edges and grazing misses.
    vec3 reflected = reflect(normalize(world_pos - CAMERA_POSITION_WORLD), vec3(0.0, 1.0, 0.0));
    float dist = (world_pos.z - cabinet_z) / max(0.001, -reflected.z);
    vec4 clip = PROJECTION_MATRIX * VIEW_MATRIX * vec4(world_pos + reflected * dist, 1.0);
    vec2 uv = clip.xy / max(clip.w, 0.001) * 0.5 + 0.5;
    uv.y += wave * 0.03 + grain * 0.001;
    vec2 border = smoothstep(vec2(0.0), vec2(0.055), min(uv, 1.0 - uv));
    float valid = border.x * border.y * smoothstep(0.0, 0.18, -reflected.z) * step(0.0, dist);
    vec3 reflection = texture(scene_color, uv).rgb;
    EMISSION = reflection * valid * (0.23 + 0.68 * grazing)
        + vec3(0.64, 0.78, 0.87) * (0.009 + grazing * 0.026 + edge * 0.031 + glint * 0.1);
    ALPHA = wet * (0.44 + 0.39 * grazing);
}
