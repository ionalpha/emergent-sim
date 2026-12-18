shader_type spatial;
render_mode unshaded, depth_draw_never;
uniform sampler2D reflection : filter_linear, repeat_disable;
uniform vec2 span;
uniform bool active_capture = false;
uniform float reflectance : hint_range(0, 1) = 0.14;
uniform float exposure : hint_range(0, 4) = 2.0;
varying vec2 pane_uv;

void vertex() {
    pane_uv = vec2(0.5) - VERTEX.zy / span;
}

void fragment() {
    float grazing = 1.0 - clamp(dot(NORMAL, VIEW), 0.0, 1.0);
    ALBEDO = texture(reflection, pane_uv).rgb * exposure;
    ALPHA = active_capture ? mix(reflectance, 0.55, pow(grazing, 5.0)) : 0.0;
}
