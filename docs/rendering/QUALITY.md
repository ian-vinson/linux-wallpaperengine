# Quality settings

They have the same names and levels as in Wallpaper Engine. What each one changes was measured there with scenes of our
own, at four different combinations of all settings.

| Option | Values | What it changes |
|---|---|---|
| `--msaa` | `none` (default), `x2`, `x4`, `x8` | Smooth edges in scenes that have a 3D model, for everything in them. It counts even if the model is hidden. Scenes without one never have smooth edges, also not 3D ones |
| `--texture-resolution` | `full` (default), `half` | `half` leaves out the biggest version of every texture that has smaller ones. Others stay as they are, and shaders are still given the full size |
| `--post-processing` | `disabled`, `enabled`, `ultra` (default) | The glow of scenes that have bloom. With `enabled`, scenes with HDR are drawn without it and get the simple glow, from `bloomstrength` and `bloomthreshold` |
| `--reflections` | `on` (default), `off` | With `off` the picture of the last frame that shaders use for reflections (`_rt_MipMappedFrameBuffer`) is black |

They only change scenes, and count from the start: use other values by starting the engine again.

Materials with `alphatocoverage` cover as many samples as they can be seen. The stock shaders leave out everything below
one half before that when they are used as GLSL, so their edges are a bit harder than in Wallpaper Engine.

Not there: the texture resolution `auto`, which was the same as `full` when measured, and the levels of shadows and
volumetric light. These always look like `ultra`. Soft shadows (PCSS) and ambient occlusion (SSAO) don't exist here.
