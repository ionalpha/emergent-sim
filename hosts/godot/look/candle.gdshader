shader_type spatial;
render_mode unshaded, cull_disabled, blend_add, depth_draw_never;

// A blue foot and a hot inner cone inside a translucent amber envelope.
uniform float bend = 0.0;
uniform vec3 lean = vec3(0.0);

void vertex() {
    MODELVIEW_MATRIX = VIEW_MATRIX * mat4(INV_VIEW_MATRIX[0], INV_VIEW_MATRIX[1],
        INV_VIEW_MATRIX[2], MODEL_MATRIX[3]);
    // Offset the top edge in world space while the base stays on the wick.
    MODELVIEW_MATRIX[3].xyz += mat3(VIEW_MATRIX) * lean * (1.0 - UV.y);
}

void fragment() {
    float h = 1.0 - UV.y;
    float x = abs(UV.x - 0.5 - bend * h * h);
    float width = 0.46 * pow(max(0.0, sin(3.14159 * h)), 0.55) * (1.0 - 0.72 * h);
    float r = x / max(width, 0.001);
    float core = (1.0 - smoothstep(0.12, 0.78, r)) * (1.0 - smoothstep(0.26, 0.8, h));
    ALBEDO = mix(vec3(0.22, 0.52, 2.3), vec3(3.6, 0.85, 0.08), smoothstep(0.06, 0.24, h))
        + vec3(4.0, 3.1, 1.4) * core;
    ALPHA = (1.0 - smoothstep(0.52, 1.0, r)) * smoothstep(0.0, 0.1, h)
        * (1.0 - smoothstep(0.72, 1.0, h));
}
