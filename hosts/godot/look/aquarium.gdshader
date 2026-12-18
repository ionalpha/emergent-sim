shader_type spatial;
render_mode depth_draw_never, cull_back;
uniform sampler2D opaque : hint_screen_texture, repeat_disable, filter_linear_mipmap;
uniform vec3 tint : source_color = vec3(0.40, 0.78, 0.77);
uniform float bend = 0.026;
uniform float thickness = 0.3;

void fragment() {
    float edge = pow(1.0 - clamp(dot(VIEW, NORMAL), 0.0, 1.0), 4.0);
    vec2 uv = clamp(SCREEN_UV - NORMAL.xy * bend / max(0.7, -VERTEX.z), vec2(0.001), vec2(0.999));
    vec3 through = textureLod(opaque, uv, 0.25).rgb;
    ALBEDO = tint * 0.12;
    EMISSION = through * mix(vec3(1.0), tint, thickness) + edge * vec3(0.22, 0.32, 0.34);
    ROUGHNESS = 0.065;
    SPECULAR = 0.7;
    ALPHA = min(0.94, thickness + edge * 0.5);
}
