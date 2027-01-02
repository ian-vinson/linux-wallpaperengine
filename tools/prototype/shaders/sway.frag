// Mural: moves what was painted to and fro, like a branch in the wind. Our own.
//
// Two slow waves of different length run over the picture, so neighbouring places move almost together and it never
// repeats quickly. How much was painted is how far a place moves, which makes soft edges join what stands still.
varying vec2 v_Place;
uniform sampler2D g_Texture0;
uniform sampler2D g_Texture1; // what was painted, from 0 to 1
uniform float g_Time;
uniform vec2 u_Reach; // {"material":"reach","default":"0.01 0.002"}
uniform float u_Speed; // {"material":"speed","default":1}
uniform float u_Waves; // {"material":"waves","default":3}
uniform float u_Show; // {"material":"show","default":0}

void main() {
    float painted = texture(g_Texture1, v_Place).r;
    float along = (v_Place.x + 0.35 * v_Place.y) * u_Waves * 6.2832;
    float swing = 0.7 * sin(g_Time * u_Speed + along) + 0.3 * sin(g_Time * u_Speed * 2.3 + along * 1.7);
    vec4 color = texture(g_Texture0, v_Place + u_Reach * painted * swing);

    // the editor shows where something was painted, also where the picture is see-through
    float mark = 0.6 * painted * u_Show;
    float cover = mark + color.a * (1.0 - mark);
    vec3 mixed = vec3(1.0, 0.1, 0.2) * mark + color.rgb * color.a * (1.0 - mark);
    gl_FragColor = u_Show > 0.0 ? vec4(mixed / max(cover, 0.001), cover) : color;
}
