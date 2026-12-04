attribute vec2 a_unit;
uniform vec4 u_rect;
uniform vec4 u_uv;
varying vec2 v_local;
varying vec2 v_uv;

void main() {
    // One logical pixel around the quad lets the rounded edge antialias outward.
    v_local = a_unit * (u_rect.zw + vec2(2.0)) - vec2(1.0);
    v_uv = u_uv.xy + (v_local / u_rect.zw) * u_uv.zw;
    vec2 position = u_rect.xy + v_local;
    gl_Position = vec4(position.x / 1280.0 * 2.0 - 1.0,
                       1.0 - position.y / 720.0 * 2.0, 0.0, 1.0);
}
