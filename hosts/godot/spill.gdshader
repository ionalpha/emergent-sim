shader_type spatial;
render_mode cull_disabled;
uniform sampler2D water : filter_linear, repeat_disable;
uniform int surface;
uniform float stain;
uniform float seconds;

float grain(vec2 p) {
    return fract(sin(dot(floor(p), vec2(12.9898,78.233))) * 43758.5453);
}

void fragment() {
    vec2 uv = UV;
    float g = grain(uv * vec2(720.,360.));
    float wet = 0.;
    vec3 base;
    if (surface == 0) {
        float line = uv.y*135. + sin(uv.x*6.+uv.y*17.)*0.9 + sin(uv.x*3.+uv.y*22.)*2.;
        float ring = sin(line*3.14) + sin(line*9.42)*0.32;
        base = vec3(.40,.195,.074) * (.91 + ring*.045 + g*.09);
        float d = texture(water,uv).r;
        float mask = smoothstep(.016,.027,d);
        float rim = mask*(1.-smoothstep(.027,.044,d));
        float ripple = sin(uv.x*71.+uv.y*28.+seconds*3.)*sin(uv.y*48.-seconds*4.);
        float glint = pow(max(0.,ripple),6.);
        base = mix(base, vec3(.012,.205,.31) + .085*d + glint*.18,mask*.88) + rim*.12;
        wet = mask;
    } else if (surface == 1) {
        float ribs = sin(uv.y*580.)*sin(uv.x*270.);
        float trim = step(.014,abs(abs(uv.x-.50)-.425));
        base = mix(vec3(.04,.19,.22), vec3(.96,.84,.61),trim) * (.83+g*.19+.08*ribs);
        wet = texture(water,vec2((14.+uv.x*6.)/32.,.5)).g;
        base *= mix(vec3(1.),vec3(.25,.46,.52),wet);
    } else {
        // An original landscape print with a wide bottom border.
        base = vec3(.96,.92,.83);
        vec2 p = (uv-vec2(.066,.055))/vec2(.868,.775);
        if (min(p.x,p.y)>0. && max(p.x,p.y)<1.) {
            base = mix(vec3(.16,.49,.60),vec3(1.,.62,.26),p.y);
            if (distance(p,vec2(.69,.31))<.14) base=vec3(1.,.9,.52);
            if (p.y>.30+abs(p.x-.32)*.82) base=vec3(.13,.24,.31);
            if (p.y>.48+abs(p.x-.74)*.75) base=vec3(.046,.16,.19);
            if (p.y>.72) base=vec3(.025,.26,.33)+grain(p*vec2(9.,85.))*.095;
        }
        wet = 1.-smoothstep(stain-.025,stain+.025,uv.x+.04*sin(uv.y*21.)+.03*g+.06);
        base *= mix(vec3(1.),vec3(.22,.36,.48),wet);
    }
    ALBEDO = base;
    ROUGHNESS = mix(.79,.16,wet);
    SPECULAR = mix(.25,.8,wet);
}
