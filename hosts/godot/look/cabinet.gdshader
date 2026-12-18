shader_type spatial;
uniform vec3 oak : source_color;
varying vec3 wood_position;

void vertex() {
    wood_position = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}

void fragment() {
    vec2 p = wood_position.xy;
    float grain = sin(p.x * 590.0 + 3.0 * sin(p.x * 79.0 + sin(p.y * 8.0)) + sin(p.y * 24.0));
    float pore = grain * sin(p.x * 130.0 + p.y * 18.0);
    ALBEDO = oak * (1.0 + 0.08 * grain + 0.055 * pore);
    ROUGHNESS = 0.47 + 0.08 * pore;
}
