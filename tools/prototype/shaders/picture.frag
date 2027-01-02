// Mural: a picture as it is. Our own.
varying vec2 v_Place;
uniform sampler2D g_Texture0;

void main() {
    gl_FragColor = texture(g_Texture0, v_Place);
}
