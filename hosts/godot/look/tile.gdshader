shader_type spatial;
uniform sampler2D reflection : filter_linear, repeat_disable;
uniform bool active_capture = false;
uniform vec3 ceramic : source_color = vec3(0.67, 0.79, 0.76);
uniform vec3 mortar : source_color = vec3(0.54, 0.55, 0.51);
uniform float glaze : hint_range(0, 1) = 0.055;
uniform vec2 count = vec2(6.0, 5.0);

void fragment() {
    vec2 cell = UV * count;
    vec2 aa = fwidth(cell);
    cell.x += 0.5 * mod(floor(cell.y), 2.0);
    vec2 edge = 0.5 - abs(fract(cell) - 0.5);
    vec2 seam = vec2(0.008, 0.016);
    vec2 coverage = smoothstep(seam - aa, seam + aa, edge);
    float face = coverage.x * coverage.y;
    ALBEDO = mix(mortar, ceramic, face);
    ROUGHNESS = mix(0.95, 0.32, face);
    if (active_capture) {
        vec2 uv = vec2(1.0 - UV.x, UV.y);
        vec2 d = 1.0 / vec2(textureSize(reflection, 0));
        vec3 blurred = texture(reflection, uv + d).rgb + texture(reflection, uv - d).rgb
            + texture(reflection, uv + vec2(d.x, -d.y)).rgb
            + texture(reflection, uv - vec2(d.x, -d.y)).rgb;
        EMISSION = blurred * (0.25 * glaze * face);
    }
}
