#ifdef GL_FRAGMENT_PRECISION_HIGH
precision highp float;
#else
precision mediump float;
#endif
uniform sampler2D u_texture;
uniform vec4 u_uv_clamp;
uniform vec2 u_size;
uniform float u_radius;
uniform float u_opacity;
uniform vec4 u_color;
uniform float u_textured;
varying vec2 v_local;
varying vec2 v_uv;

void main() {
    vec2 delta = abs(v_local - u_size * 0.5) - u_size * 0.5 + vec2(u_radius);
    float distance = length(max(delta, vec2(0.0)))
        + min(max(delta.x, delta.y), 0.0) - u_radius;
    float coverage = 1.0 - smoothstep(-0.5, 0.5, distance);
    vec4 sample_color = vec4(1.0);
    if (u_textured > 0.5)
        sample_color = texture2D(u_texture, clamp(v_uv, u_uv_clamp.xy, u_uv_clamp.zw));
    // Texture uploads are already premultiplied so linear filtering cannot
    // introduce dark fringes around transparent artwork. Tint is straight alpha.
    float factor = u_color.a * u_opacity * coverage;
    gl_FragColor = vec4(sample_color.rgb * u_color.rgb * factor,
                       sample_color.a * factor);
}
