# Where features and fixes came from

One line per fix or feature brought into, or written for, this fork. Commits keep their original
author. "Adapted" means the change was fitted to this fork's code.

## Merged upstream fixes (Almamu/linux-wallpaperengine, GPL-3.0)

| Upstream commit | What | How it was brought in |
|---|---|---|
| `681acde` (#677) | Wayland frame pacing | Unchanged |
| `a76a18a` (#670) | `--hwdec` option | Unchanged |
| `96da7d9` (#643) | X11 window list leak | Unchanged |
| `1a856e8` (#634) | No audio device with `--silent` | Unchanged |
| `9e47eec` (#700) | Album art listener cleanup | Unchanged |
| `a0ddce5` (#694) | PulseAudio capture stream leak | Unchanged |
| `40e40b5` (#704) | Start and run without PulseAudio | Test list merged |
| `eff5d74` (#692) | `"particle": "None"` | Adapted: parser half only |
| `01bebb2` (#652) | Scalars where a vector is expected | Adapted: without the padding change |
| `bbd59c0` (#613) | Resolved size for effect buffers | Adapted: our authored size is the fallback |

Not brought in because this fork already had its own fix: `58a7f14`, `5da5073`, `84e3b26`, `cc31c51`.

## Open upstream pull requests

Origin checked on 27 December 2026 by reading the whole diff, description, commit messages and
comments.

| Pull request | Author | How the behaviour was worked out | How it was brought in |
|---|---|---|---|
| [763](https://github.com/Almamu/linux-wallpaperengine/pull/763) | AakrishtSP | Shader compiler errors and the `#if` around the include | Adapted to our include hoisting |
| [719](https://github.com/Almamu/linux-wallpaperengine/pull/719) | ziggityzack | CSS colour notation | Unchanged |
| [750](https://github.com/Almamu/linux-wallpaperengine/pull/750), `d800d31` only | jsilverhand48 | Triangle winding after the Y flip | Unchanged |
| [750](https://github.com/Almamu/linux-wallpaperengine/pull/750), the rest (`ec4bbc4`, `8018b57`, `b42bd42`, `2d7650f`) | Matthew Snyder, kuroamescript | Structure of the puppet files, compared side by side with the running program. The PR says AI helped, and nothing in it points to decompiled code | Adapted: own reader in `PuppetParser`. The vertex layout comes from the flags stored with each mesh, checked on all 244 puppet files installed here, instead of being guessed. Several meshes per file still work, and the canvas stops at the edge of the scene. Left out: its text, `orthogonalprojection` and `cropoffset` changes |
| [751](https://github.com/Almamu/linux-wallpaperengine/pull/751) | kuroamescript | Shader compiler errors and public HLSL rules | Debug variable renamed |
| [723](https://github.com/Almamu/linux-wallpaperengine/pull/723) | Zack Finer | What Hyprland and sway send when a monitor goes away and returns, and Wayland's documentation | Adapted: waits together with our control socket |
| [736](https://github.com/Almamu/linux-wallpaperengine/pull/736) | Peter Stacko | Wayland messages from KWin after a refresh rate change | Unchanged |

Compared with Wallpaper Engine and left out because no wallpaper visibly improved:
[764](https://github.com/Almamu/linux-wallpaperengine/pull/764) (X/Y angles of image layers) and
[757](https://github.com/Almamu/linux-wallpaperengine/pull/757) (`engine.userProperties`). On hold:
[762](https://github.com/Almamu/linux-wallpaperengine/pull/762) (lighting).

## Written for this fork

| What | Source |
|---|---|
| Particle `colorrandom` as 0-255 | Value ranges in installed wallpapers and stock presets: 2,609 values, none in 0-1 |
| `tools/compare/` | Our own; uses KWin's public ScreenShot2 D-Bus interface |
| Control socket | Our own design, see `docs/CONTROL_SOCKET.md` |
| `--capabilities`, pausing and sound while running | Our own design; uses the documented functions of SDL, mpv and CEF |
| Display settings (position, zoom, flip, speed, colours) | Our own design. Positions work like CSS `background-position` (W3C CSS Backgrounds), hue is the `hueRotate` matrix of W3C Filter Effects, speed and repeat use mpv's documented `speed`, `loop-file` and `keep-open` |
| Options, files, folders and sound for web wallpapers | Wallpaper Engine's public documentation for web wallpapers (docs.wallpaperengine.io) |
| Picture options of scenes | `usertextures` in the material files names an option of `project.json`. Reproduced with 3233141951, 2067939514, 3462491575, 2902406982 and 3526096300: their author's picture was missing. 3233141951 now looks like the recording of the running program |
| Textures cached per wallpaper | Reproduced with 2388299037 and 2183937834 on two monitors: both have a `materials/base.tex`, and the second monitor showed the first one's |
| Shaders freed with their pass | Found with LeakSanitizer while changing wallpapers in a running engine |
| `tools/compare/private.py` | Our own; uses bubblewrap's documented options |
| Videos as picture options were invisible | Found with 2067939514: the player drew while the scene had switched off writing transparency |
| Single videos and pictures, pages without a `project.json` | Our own work |
| Texture flags we don't know are ignored | Listed the flags of every installed texture: 8 wallpapers were refused because of bits 20 to 23, and all of them read fine without knowing those |
| Reader for 3D models | Structure worked out from the 184 installed models, checked with a separate script that walks through all of them. Normals and winding were compared for the one of 3047596375 |
| Additive puppet animations count from the rest pose | 3521337568: the first frame of one animation is 304 to the right and 241 below the drawn pose, exactly what was missing compared with the recording of Wallpaper Engine. In 3238423642 all ten animations start in the same pose, which isn't the drawn one |
| Cameras placed in a scene | The recording of 3521337568 (starts at zoom 3 on the planet, ends in the middle), and 3477054430 and 3737268876 for 3D |
| `getCameraTransforms()`, `setCameraTransforms()` | Wallpaper Engine's public SceneScript documentation. How `eye` and `up` work in flat scenes follows from the calculation in the script of 3259311812 |
| `getEffect()` and its materials, `getLayerIndex()` by name, nothing returned from `update()` | Wallpaper Engine's public SceneScript documentation |
| Text options of scripts stay text | Public SceneScript documentation, reproduced with 3662790108 |
| Scripts on groups, lights and unsupported layers | Reproduced with 3248239912, whose groups hold the data for all its other scripts |
| `engine.frametime` in the first frame | Reproduced with 3047596375: its script divides by it |
| Colours written as `1,2,3` | Stock and installed shaders; reproduced with 3248239912 |
| Depth buffer, orientation and winding of 3D scenes | OpenGL's documentation. 3047596375 draws its outlines with a turned-around shell, which only looks right if all three are |
| Matrices for lit layers | The public shader text of `genericimage4`, which multiplies the two on its own |
| Hidden layers other layers take their picture from, layers a script shows later | The `dependencies` and `_rt_imageLayerComposite_<id>_a` entries in the scenes of 24 installed wallpapers. The Earth in the recording of 3521337568 is made this way |
| Solid layers with the size `0 0` aren't drawn | The three installed wallpapers with one only keep a script on it: 3144581407, 3300031038, 3603711180 |
| Constants calculated from uniforms in shaders | The compiler error of the workshop shader in 3357524180, and the text of the OpenGL extension `GL_ARB_shading_language_420pack` |
| Rows of textures follow each other without a gap | OpenGL's documentation of `GL_UNPACK_ALIGNMENT`; found with AddressSanitizer |
| `tools/compare/test_scenes.py` | Our own scenes, models and shader |
| How far layers move with the mouse, and how fast | Wallpaper Engine's public documentation says depth 0 stands still, children go by their topmost parent, and what amount, delay and influence are for. The distances were measured: small scenes of our own with coloured squares were recorded in the running program with the mouse in four places. Every square is at `depth * amount * ((layer - camera) - influence * (mouse - middle))` from its place, to the pixel, in six scenes with different settings. With nine delays at 30 frames per second, and two of them at 15 and 60, each frame covers `10 * (1 - delay / 3) * frame time` of what's left. A layer that doesn't say how deep it is has depth 1, as documented: in the recordings such a square is where 1 puts it, with the mouse in three places |
| `g_ParallaxPosition` | The public shader text of `depthparallax` uses it. A shader of our own that shows the value as a colour was recorded in the running program |
| Particles and text follow their parents, text can be turned | The same kind of recording, with particles, text and squares in scaled and turned groups |
| Layers fixed to a point of a puppet | The points are a list of bone, name and matrix behind the skeleton, readable in the puppets of 23 installed wallpapers. 3448290956 now looks like its recording |
| The name of a layer's own buffer in an effect means the picture before that effect | 78 installed wallpapers have 123 of these. For 113 the effect's own file binds `previous` in the same place anyway, the other ten are the first texture of an effect's first pass. Reproduced with 3353695150 and 3152793212, which were black |
| Automatic scene size | 1257854882, the only installed wallpaper with it: its layer covers the scene exactly |
| 3D models in flat scenes | 2916644233 compared with its recording |
| Zoom of a scene | Small scenes of our own, recorded in the running program: 1.5 enlarges the finished picture around its middle, parallax included. Under a camera layer with 1.2 it's 1.8, and with a script that sets 2 it's 3, so they multiply. A script reads 1 for a scene with 1.5. The public documentation says a camera layer overrides the zoom of a script, which the recording shows too |
| Camera shake | Small scenes of our own, recorded in the running program at 30 frames per second, with one setting changed at a time. The picture follows `cos(t)` and `sin(4/3 t)`, with the time multiplied by the square of the speed. That was measured at speeds 0.5, 1, 1.5, 2 and 3. It moves by 1% of the scene's height times the amplitude. With a roughness above 0.1 the distance is raised to the power of roughness³, fitted at eight values from 0.12 to 2. In 3D scenes the camera itself moves by a tenth of a unit, along the world's axes with a third part of `sin(t)`, which a camera turned by 90° shows. The public documentation names the settings, but says nothing about the curve |
| What the rate, count and color of a particle layer do, bursts, and the delay of sphere emitters | Scenes of our own with one setting changed per row, recorded in the running program. The rate is how fast time passes for the whole system. The count changes how fast particles appear, but neither how many there can be nor a burst. A color replaces the particles' own one, even when it's white, and its square is what's drawn: 0.2, 1, 0.6 comes out as 0.05, 0.96, 0.36. After a burst of five at one per second, the next one appears after six seconds |
| Start time of particle systems | Wallpaper Engine's public documentation: the system is simulated for that time when it's created. A scene of our own with six start times, recorded in the running program, shows the particles where they'd be after that many seconds. A negative one counts as none |
| Rope trails | Wallpaper Engine's public documentation: the length is how many seconds of the particle's movement the trail reaches back, the segments and the subdivision make it smoother. Scenes of our own, recorded in the running program, show the rest: the tail jumps by a fraction of the length, one part per segment, and leaving the segments out looks like four. The texture spans the trail from the particle to its end. How the shader counts the pieces is in the installed `genericropeparticle.vert` |
| Where a rope is drawn | The installed `genericropeparticle.vert` draws the whole width on one side of the points when there's no geometry shader. A scene of our own with a wide rope and dots on the same particles, recorded in the running program, shows the dots in the middle of it |
| Child particle systems | Wallpaper Engine's public documentation names the types and settings, and the format is in the particle files of installed wallpapers. Scenes of our own, recorded in the running program, show the rest: where a child is and how its scale and angles count, that children are drawn over their parent and later ones over earlier ones, when copies appear, how many there can be, what happens when their particle dies, how the start time of parent and child go together, and that the layer's changes and its projection count for children too |
| Which way up particles are | A scene of our own with an installed light shaft texture in eight variants (turned, spinning, tilted, on turned and stretched layers), recorded in the running program. They were upside down and turned the wrong way before |
| Color changes of particles in a layer with a color | 42 combinations of a layer color, a particle color and a change, in scenes of our own recorded in the running program. Hue, saturation and brightness of the change move by the difference between the layer's color and the particle's own one, before the colors are blended. Without an own color, the start of the first change takes its place and the layer's color counts once instead of twice. Several changes are multiplied |
| What the speed of a layer does to turning particles | A scene of our own with eight variants, recorded in the running program: the angle they start with stays, and how fast they turn is multiplied once |
| Scripts on the settings of a scene | Wallpaper Engine's public script documentation lists the settings of `thisScene`. Scenes of our own with scripts on the background color, glow, shake, zoom and field of view, recorded in the running program, show the rest: every setting follows its script while it's running, they run before the scripts of all layers, a script that returns nothing leaves its setting alone, and `thisLayer` and `thisObject` are one object with the settings. We use the scene itself for that object, which also has functions such as `getLayer` that the real one doesn't have |
| Scripts on the text of a layer | Scenes of our own, recorded in the running program: they are the same as all other scripts, with every function and `shared`, and a number they give is shown as text. Before, they ran on their own with a few stand-ins |
| Vectors in scripts | Wallpaper Engine's public script documentation lists the functions. A scene of our own that shows the answers of 90 expressions as colors, recorded in the running program, shows how they behave: they are plain objects, what a script reads from a layer is a copy, and angles are in degrees |
| Loops, mirrors, pauses and the way back in timelines | The options are in the scene files of 72 installed wallpapers. Scenes of our own, recorded in the running program, show the rest: `startpaused` holds the first frame, `wraploop` glides from the last key to the first one, a mirror goes back the way it came, and the value is set again in every frame, before the scripts run |
| Sounds that wait for a script | The setting `startsilent` in the scenes of installed wallpapers. A small scene of our own, asked in the running program: the sound is not playing until a script starts it, and scripts see a muted one as playing |
| When scripts run, and what they find in `thisObject`, `thisLayer` and `thisScene` | Wallpaper Engine's public script documentation lists the functions. Scenes of our own that show the answers of some 200 expressions as colors, recorded in the running program, show how they behave: all scripts run once, then all `init`, then all `applyUserProperties`, in the order of the scene file. A layer is always the same object. Values only take their own kind, and angles are in degrees |
| Timelines, puppets, videos, particles and animated textures in scripts | The public script documentation, and the same kind of scenes for timelines and particles. The animations, bones and attachment points of puppets were asked with two puppets of installed wallpapers. How videos and animated textures behave follows the documentation only |
| Layers made by scripts | The public script documentation, and a scene of our own that makes, sorts and destroys layers in the running program |
| Mouse events of layers | The same: only layers under the mouse get them, all of them, even hidden or covered ones, with the place in their own pixels |
| Music in scripts | Wallpaper Engine's public script documentation: times are in seconds, and the events have more fields than we gave. Events only come when something changed |
| Parents that scripts change, and options that scripts write to | The public script documentation has `setParent`. A scene of our own, asked in the running program, shows what the layer keeps, that it can't become its own parent, and that the options and the functions of `WEMath` are ordinary JavaScript |
| Particles that are there from the start, with settings that scripts change | Scenes of our own, recorded in the running program: that time passes before any script runs, so they keep the values of the scene file |
| The handles of timeline keys | Curves of our own with 21 different handles, read out by scripts in the running program |
| Where text is, and how big | Wallpaper Engine's public documentation: sizes are points at 300 dots per inch. Scenes of our own, asked and recorded in the running program, show the rest: the sizes scripts read for 45 texts, and the place of the letters for all alignments, rows, spacings, widths and paddings. Letters come from FreeType, HarfBuzz and fontconfig. The open pull requests 662, 716 and 720 of the original project estimate the size instead, so none of their code is used |
| Settings of effects with the name of a layer's setting, and how often color and opacity of a layer count | The stock shader `opacity` calls its setting `g_UserAlpha`. Squares of our own with effects, layer opacity and blend modes, recorded in the running program, and small shaders of our own that show what they get: a setting of the shader wins, the layer's color and opacity count in the first pass, and blending doesn't count them again. Materials with settings for opacity and brightness ignore those of the layer |
| Effects and blend modes on text | Scenes of our own, recorded in the running program. A small effect of our own shows the picture that effects get: a copy of what's behind the text without opacity, with the letters blended into it, so the opacity counts three times in the end. The padding is part of it, and so is an opaque background |
| Web: helper processes in a group of their own | Our own. Measured with 63 web wallpapers: 22 left their temporary profile behind when the whole process group was stopped, now none |
| Web: no links, windows, dialogs, permissions or pages inside of pages | Wallpaper Engine's public documentation, and a page of our own in the running program: frames stay empty there. 1748506393 showed a glow at a mouse that didn't move |
| Web: names of files | Wallpaper Engine's public documentation says that paths in options are encoded. A page of our own in the running program loads names with spaces, "#", "%" and another case. Parts of files (byte ranges) come from pull request 729 of the original project by Rixmerz |
| Web: music, settings, pausing, utilities, order of events | Wallpaper Engine's public documentation for web wallpapers, and a page of our own that reports every call it gets in the running program. How the colors of an album picture are chosen isn't documented, that part is our own |
| Web: data that is kept | Wallpaper Engine's public documentation: `localStorage` stays after a restart. Ours is kept for each wallpaper, not for each monitor |
| Web: sound only after the options | 893418273 calculated with an option it did not have yet, and its circle never appeared. In the running program it does |
| Timelines that share their pace, finding them by property, playing mirrored and backwards | Wallpaper Engine's public documentation, and scenes of our own in the running program whose scripts report every frame |
| Events of timelines and puppet animations | Wallpaper Engine's public documentation for what scripts get. When they come, in which order and for which scripts: scenes of our own in the running program (loops, mirrored, once, backwards, jumps, pauses). Where puppet files have them: the files of 3463692991 and 3253330537 |
| Textures that belong to one layer | 51 installed wallpapers have an `instance` with textures in their scene file. The icons in 3577990983, compared with a recording of the running program |
| Shaders that are only valid in HLSL | Wallpaper Engine compiles them as HLSL on Windows. What that takes was asked with small effects of our own in the running program, and its public log names the errors of the ones it refuses. Changed varyings and those that follow the vertex shader: pull request 698 of the original project by jsilverhand48, solved in another way |
| Settings of shaders: one name for two of them, and defaults | The stock shader `foliagesway` has two settings in `g_Speed`. Small effects of our own in the running program show the rest: which default counts, and what is made of missing, short and odd ones |
| Effects that come and go, and compose layers that others use | The idea to follow the visibility while running is from pull request 562 of the original project by LogosZR. Scenes of our own and recordings of 2974757317 and 2983846453 in the running program |
| Corners, matrices, frame time and mouse state for shaders | Small effects of our own that show these values as colors, asked in the running program for turned and stretched layers, in the last pass and the ones before |
| Sprite sheets of particles | Sheets of our own with grey pictures, recorded in the running program: 22 variants of mode, speed, size and padding |
| Framebuffers of effects: formats, sizes and swapping them | The stock fluid simulation needs all of it. Effects of our own that show the size, the range and the order as colors, in the running program |
| Depth of texts in flat scenes | 3675966045 and 3151551777 have texts far in front of the picture, recorded in the running program |
| Layers keep their place although others use their picture | Recording of 3151551777 in the running program |
| Comments with the settings of shaders | 13 wallpapers write them without a space. 41 ways to write them in effects of our own, asked in the running program |
| Effects of puppets come before their shape | One real puppet with 23 combinations of effects of our own, opacity, tint, blend modes and layers that use it, in the running program |
| Lights on flat layers | The formula for one light is in the stock shaders, which wallpapers load themselves. What it's given was read off with a formula of our own in its place that paints the values it gets, in scenes of our own in the running program: point, spot, tube and directional lights and the older kind, cones, turned and stretched parents, hidden ones, and how many count. That shaders need the layer's place in the scene, and the names of the older values, are from pull request 762 of the original project by tguless. Its falloff isn't used, its author calls it approximate |
| Lit 3D models | Their own materials and the stock shaders say how they are lit. The tangents are the four numbers after the normal in the installed model files. Compared with recordings of 3477054430 and 3737268876 in the running program |
| Images and texts in 3D scenes | They have the same place, angles and scale as models there. Compared with recordings of 3453730450, 3470948192, 3477054430, 3662790108 and 3737268876 in the running program |
| 3D models with bones | The bones and animations are in the same format as the ones of puppets, the four bones of every vertex and their weights are between tangent and texture coordinates in the installed model files. The stock shader moves the vertices. Compared with a recording of 3737268876 in the running program |
| Textures with other pictures for some options | Eight files of 3737268876, their conditions are texts in the file |
| Fog, how materials are blended, and the picture for reflections | Squares of our own in a 3D scene in the running program: small shaders that show their settings and values as colors, for every kind of fog and blending. The picture for reflections is the frame before, because it also shows what is drawn later |
| Combined masks and the format of normal maps | The comments of the installed shaders name the parts of a mask (`components`) and ask for the format (`formatcombo`). Counted in all installed wallpapers: bits 20 to 23 of the texture flags are only set for such masks, in the order of the parts. The lit windows of 3477054430 and the moon of 3453730450 look like in the running program with it |
| Camera paths | The files next to the scene are timelines like all others, with a place, a target and an up direction. What they are relative to, their order, the shuffled rounds, and what happens at the end or while the camera is hidden: 20 scenes of our own in the running program, with a plane that shows where the shader thinks the camera is |
| Particles in 3D scenes | Scenes of our own in the running program: squares in turned, scaled and nested layers seen from two sides, and sphere emitters. The fairy of 3737268876 has its glow with it |
| Depth of layers and models | 48 pairs of squares of our own in the running program, a near one drawn first and a far one after it: only things with normal blending hide what is behind them, whatever their material says. Models without depth settings in their material always had them on here. The clock and the arrow of 3453730450 are in front of its rings with it |
| Transparent sorting | The documented setting `transparentsorting`. 16 pairs of squares of our own with and without it in the running program: opaque models come first, then everything else from back to front by the depth of its middle. Ten models with two parts: the opaque ones always come first, also without the setting |
| Light that can be seen in the air | The documented settings `castvolumetrics`, `density` and `volumetricsexponent`. Lights of our own in flat and 3D scenes in the running program, brightness from the middle outwards: point, spot and directional lights have beams, tubes don't. Where they are drawn between other layers: squares of our own in front of and behind them. Compared with recordings of the four installed wallpapers that have some |
| Pictures of texts that other layers use | The square clock of 3737268876. Texts of our own used by other layers in the running program: with a background, padding, opacity, effects, and while hidden |
| Shadows of directional lights | Which matrices, distances and offsets shaders get was read off with shaders of our own that paint them, in scenes of our own in the running program. What throws a shadow: 20 squares with different materials and settings on a wall. How soft and how far off they are: the edges in the same recordings. Compared with 3737268876 and 3453730450 |
| Outlines of texts | The documented settings `outline`, `outlinecolor` and `outlinethickness`. Letters of our own in the running program: thickness, corners, opacity, scale, alignment, and what other layers get. FreeType draws them |
| Particles are replaced without a gap | The glow of 3737268876 went out for one frame every second. One particle of our own that always comes back, recorded frame by frame in the running program |
| Glow of HDR, and how wide bloom is | The stock shaders `hdr_downsample` and `combine_hdr` say what one step does. How many steps, how big, which are smooth and which numbers they get was read off with shaders of our own in their place in the running program. That only HDR and bloom together keep more than white, that `brightness` counts then, that both kinds of bloom go by the size on the screen, and what scripts can change: scenes of our own. The real program shows linear light in the recordings, so they were turned back first. Compared with 23 installed wallpapers |
| Layers of flat scenes turned around every axis | The background of 2920316068 was upside down. 112 images and texts of our own in the running program: turned around all axes, in turned and uneven groups, and with every alignment |
| How deep flat scenes are | The ring of 3354366708 was cut in half. Squares of our own at 60 distances in the running program, with three sizes of the scene and other settings of the camera: always 2000 to each side |
