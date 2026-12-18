shader_type spatial;
render_mode cull_disabled, vertex_lighting, diffuse_burley, specular_disabled;

uniform vec3 points[102];

void vertex() {
    vec2 grid = UV * vec2(16.0, 5.0);
    ivec2 cell = min(ivec2(grid), ivec2(15, 4));
    vec2 t = grid - vec2(cell);
    int i = cell.y * 17 + cell.x;
    vec3 a = mix(points[i], points[i+17], t.y);
    vec3 b = mix(points[i+1], points[i+18], t.y);
    VERTEX = mix(a, b, t.x);
    VERTEX.x = mix(a.x, b.x, smoothstep(0.0, 1.0, t.x));
    VERTEX.y += smoothstep(0.75, 1.0, UV.y) * 0.009 * cos(50.265482 * UV.x);
    vec3 across = b - a;
    across.x *= 6.0 * t.x * (1.0 - t.x);
    vec3 down = mix(points[i+17] - points[i], points[i+18] - points[i+1], t.x);
    NORMAL = normalize(cross(across, down));
}

// Fade each thread into its average coverage once the weave is smaller than a pixel.
float thread(float x, float width) {
    float px = max(fwidth(x), 0.001);
    float yarn = 1.0 - smoothstep(width - px * 0.5, width + px * 0.5, abs(fract(x) - 0.5));
    return mix(yarn, 2.0 * width, smoothstep(0.35, 1.0, px));
}

void fragment() {
    vec2 yarn = UV * vec2(252.0, 72.0);
    vec2 pattern = vec2(yarn.x + yarn.y, yarn.x - yarn.y);
    float warp = thread(pattern.x, 0.105);
    float weft = thread(pattern.y, 0.085);
    float weave = warp + (1.0 - warp) * weft;
    float border = max(1.0 - smoothstep(0.045, 0.055, UV.y), smoothstep(0.952, 0.96, UV.y));
    vec2 tile = vec2(fract(UV.x * 16.0) - 0.5, (UV.y - 0.85) * 4.57);
    float diamond = abs(tile.x) + abs(tile.y);
    float lace = 1.0 - smoothstep(0.028, 0.065, abs(diamond - 0.42));
    lace += 1.0 - smoothstep(0.085, 0.13, length(tile));
    float fold = 0.84 + 0.16 * cos(UV.x * 50.265482);
    ALBEDO = vec3(0.96, 0.91, 0.77) * fold;
    BACKLIGHT = vec3(0.65, 0.60, 0.51);
    ROUGHNESS = 0.96;
    ALPHA = clamp(weave + border * 0.5 + lace * 0.45, 0.04, 0.95);
}
