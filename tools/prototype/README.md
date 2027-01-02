# Throwaway test for scenes made in Mural

Step S0 of the plan for the scene editor. **Nothing here is meant to stay.** It answers two questions: can this engine
draw a scene that has nothing of Wallpaper Engine in it, and how fast does the picture follow a brush?

| File | What it is |
|---|---|
| `mural_scene.py` | Turns a version 2 `mural.json` into the objects the engine knows. Makes the example, with pictures it draws itself |
| `shaders/` | Our own: a picture, painted sway, and round particles |
| `canvas.py` | A small window like the editor's canvas: paints a mask and shows the engine's picture |
| `test_scene.py` | Draws the example with the Steam folder hidden and no assets folder, and checks it |
| `test_painting.py` | Moves a real pointer and measures how long until the painted place looks different on the screen |

In the engine this needs `paint` on the control socket and `LWE_PREVIEW`, both only on this branch.
