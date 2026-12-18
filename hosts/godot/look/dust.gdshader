shader_type spatial;
render_mode cull_disabled, depth_draw_never, specular_disabled;
varying float resting;

void vertex() {
    resting = abs(MODEL_MATRIX[2].y);
    if (resting < 0.5) {
        MODELVIEW_MATRIX = VIEW_MATRIX * mat4(INV_VIEW_MATRIX[0], INV_VIEW_MATRIX[1],
            INV_VIEW_MATRIX[2], MODEL_MATRIX[3]);
    }
}

void fragment() {
    float r = length(UV - vec2(0.5));
    ALBEDO = mix(vec3(0.98, 0.89, 0.71), vec3(0.48, 0.39, 0.31), resting);
    ALPHA = (1.0 - smoothstep(0.03, 0.5, r)) * mix(0.25, 0.18, resting) * smoothstep(0.24, 0.75, length(VERTEX));
}

void light() {
    float forward_peak = pow(max(dot(-LIGHT, VIEW), 0.0), 5.0);
    DIFFUSE_LIGHT += ALBEDO * LIGHT_COLOR * ATTENUATION * mix(0.76 + 0.68 * forward_peak, 0.22, resting);
}
