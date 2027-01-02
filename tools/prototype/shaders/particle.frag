// Mural: a small picture at every particle. Our own.
varying vec2 v_Place;
varying vec4 v_Color;
uniform sampler2D g_Texture0;

void main() {
    gl_FragColor = texture(g_Texture0, v_Place) * v_Color;
}
