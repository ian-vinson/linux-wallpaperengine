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
