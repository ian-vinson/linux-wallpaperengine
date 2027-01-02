// Mural: a small picture at every particle, turned towards the screen. Our own.
uniform mat4 g_ModelViewProjectionMatrix;
attribute vec3 a_Position;
attribute vec4 a_TexCoordVec4; // corner, turn, size
attribute vec4 a_Color;
varying vec2 v_Place;
varying vec4 v_Color;

void main() {
    vec2 corner = (a_TexCoordVec4.xy - 0.5) * a_TexCoordVec4.w;
    float c = cos(a_TexCoordVec4.z);
    float s = sin(a_TexCoordVec4.z);
    vec2 turned = vec2(c * corner.x - s * corner.y, s * corner.x + c * corner.y);

    gl_Position = g_ModelViewProjectionMatrix * vec4(a_Position.xy + turned, a_Position.z, 1.0);
    v_Place = a_TexCoordVec4.xy;
    v_Color = a_Color;
}
