# Control socket

`--control-socket <path>` makes the engine listen on a Unix socket, so another program can change wallpapers without
restarting it. Only the user running the engine can connect. The socket is removed when the engine stops.

Requests and answers are JSON objects, one per line. If a request has an `id`, its answer has the same one. Every
request gets one answer, in order, except `pointer`. Only connections that asked for them get events.

```sh
echo '{"cmd":"status"}' | socat - UNIX-CONNECT:/run/user/1000/lwe.sock
```

An answer has `"ok": true`, or `"ok": false` with a `code` and an `error` for people to read.

## What an engine can do

`linux-wallpaperengine --capabilities` prints a JSON object and exits, without needing a wallpaper or a screen:

| Field | Meaning |
|---|---|
| `name`, `version` | Which engine this is |
| `protocol`, `commands` | The same as in the answer to `status` |
| `events` | The events it can send, see below |
| `options` | Every command line option |
| `display` | The fields of the display settings, see below |
| `choices` | The values allowed for some of the options |

An engine without this option doesn't print JSON.

## Requests

| `cmd` | Fields | What it does |
|---|---|---|
| `status` | | Answers with `protocol` (1), `commands`, `screens` (name and wallpaper path of each, also while a monitor is off), `active` (the ones that are on), `playback` (`paused`, `volume`, `muted` and `fps`), `sizes` (`width` and `height` of the wallpaper's picture by screen) and `ready` (every wallpaper has drawn a picture; for pages that's more than an empty background. After 5 seconds nobody waits for it any longer) |
| `set-wallpaper` | `screen`, `path`, optional `properties`, `scaling`, `display` and `transition` | Replaces the wallpaper. Properties, scaling and display settings that aren't given go back to their defaults. Without a transition the new wallpaper is there at once. The answer comes once the new wallpaper is loaded |
| `set-properties` | `screen`, `properties` | Changes properties of the wallpaper that's already there. Choosing another picture for a scene loads the scene again |
| `set-display` | `screen`, `display` | Changes how the wallpaper is shown, see below. Everything that isn't given goes back to its default |
| `set-playback` | optional `paused`, `volume` (0 to 100), `muted` and `fps` (0 for no limit) | Changes what is given, for all screens, and leaves the rest. While paused the last picture stays, there is no sound, and animations go on from the same place later. A new wallpaper or monitor is still drawn for a second. Scenes that have to be loaded again for another resolution wait until it goes on. While paused, the scripts, videos and sounds of web wallpapers stand still, too. They only know sound on and off |
| `set-preview` | `size`: width and height, 16x16 to 3840x2160 | Only with `--preview-file`, see below |
| `paint` | `screen`, `layer` and `effect` (numbers from 0), `file`, `size` and `area` | Only for wallpapers made with Mural, see below |
| `pointer` | `screen`, `x`, `y`, optional `left` and `right` | Moves the pointer. `x` and `y` go from 0 to 1, starting at the top left corner; `left` and `right` are true while the button is down. No answer |
| `subscribe` | | Answers with `connected`, and from then on sends the events below on this connection |

`scaling` is `default`, `stretch`, `fit`, `fill` or `original` (one pixel of the wallpaper is one pixel of the screen).

`properties` are the names from the wallpaper's `project.json` with their values as text. To start with different ones on
every screen, use `--screen-properties '<json>'` after its `--screen-root`; `--set-property` is for all of them.

## Display settings

`display` is an object, in `set-display`, in `set-wallpaper` and as `--display '<json>'` after a `--screen-root`. It
works for every type of wallpaper unless the table says otherwise. Numbers outside the range are moved into it, anything
else that makes no sense is a `bad-request` and changes nothing.

| Field | Values | Default |
|---|---|---|
| `scaling` | As above | `default` |
| `x`, `y` | 0 to 100. 0 puts the left or top edges of wallpaper and screen together, 50 the centres, 100 the right or bottom edges. The same for a flipped wallpaper | 50 |
| `zoom` | 10 to 1000 percent | 100 |
| `flip-x`, `flip-y` | true or false | false |
| `speed` | 5 to 1000 percent. Not for web wallpapers | 100 |
| `volume` | 0 to 100, on top of the volume for all screens. Web wallpapers only know sound on and off | 100 |
| `muted` | true or false | false |
| `brightness`, `contrast`, `saturation` | 0 to 400 percent | 100 |
| `hue` | -360 to 360 degrees | 0 |
| `audio-response` | false: the wallpaper doesn't react to sound | true |
| `repeat` | Videos only. false: stop at the last picture | true |
| `parallax` | Scenes only. false: the layers stay where the scene puts them and don't follow the mouse, as if its camera parallax was off. `--disable-parallax` does that for all wallpapers, and wins | true |
| `mouse` | Scenes and web pages. false: nothing follows the mouse or reacts to clicks. Scripts and effects see it in the middle of the screen, particles don't appear at it or get pulled by it, and a page is told that it left. `--disable-mouse` does that for all wallpapers, and wins | true |
| `border` | `#rrggbb`, the colour where the wallpaper doesn't reach | The wallpaper's own |

`--capabilities` lists the fields an engine knows in `display`. It ignores others, and engines without that list don't
know `parallax`.

A wallpaper that covers the screen covers it in every position. There is only a gap if the zoom or the scaling makes the
wallpaper smaller than the screen.

## Transitions

`transition` in `set-wallpaper` is an object with the name of the `effect` and optionally its `duration` in milliseconds:
1500 if it isn't given, 10000 at most, and 0 is the same as no transition. `--capabilities` lists the names in
`transitions`. An unknown name is a `bad-request` and changes nothing.

The last picture of the old wallpaper stands still and goes away on top of the new one, which moves already. The answer
comes when the transition begins. Another change in the meantime starts from what the screen shows at that moment.

The effects are the ones of Wallpaper Engine. Their shader is read from its assets
(`shaders/HLSL/dx11playlisttransition.*`); if that isn't possible, the old wallpaper just fades.

## Events

An event has an `event` instead of `ok`.

| `event` | Fields | When |
|---|---|---|
| `connected` | `connected`: `x`, `y`, `width` and `height` of every monitor by name, with or without a wallpaper | A monitor comes, goes, moves or changes size (Wayland only) |
| `shortcut` | `screen`, `name` | Somebody clicked something in a scene that opens a `usershortcut` option, at most once for every click. `name` is the option. The engine never opens anything: only open what the user chose for it, never the value in `project.json` |

## Codes

| `code` | Meaning |
|---|---|
| `bad-request` | Not valid JSON, or a field is missing or has the wrong type |
| `unknown-command` | This version doesn't know the command |
| `unknown-screen` | The engine isn't drawing on that screen. Restart it with the screen you need |
| `load-failed` | The wallpaper can't be loaded. The previous one stays |
| `restart-required` | Changing to or from a web wallpaper needs a restart |
| `screens-off` | Every monitor is off. Try again once one is back |
| `failed` | Anything else |

New commands and fields can appear without a new `protocol` number. Ignore the ones you don't know.

## For editors

An editor can show the real picture of a wallpaper as a part of its own window:

```
linux-wallpaperengine --window 0x0x16x16 --window-hidden --preview-file FILE --control-socket SOCKET --fps 60 FOLDER
```

The engine draws the wallpaper in its own size and keeps the newest picture, made smaller, in FILE. That is best a file in
memory, like one in `$XDG_RUNTIME_DIR`. `set-preview` chooses the size, which is 1280x720 at first.

| Bytes | What |
|---|---|
| 0 to 7 | How many pictures there were. Number n is in place n % 2, and the other place is for the next one |
| 8 to 23 | Width and height of place 0, width and height of place 1, 32 bits each |
| from 4096 | Place 0: rows from top to bottom without gaps, 4 bytes for each pixel: blue, green, red, nothing |
| from 33181696 | Place 1 |

All numbers have the order of the processor.

`paint` replaces a part of what was painted for an effect, without loading anything again. `file` has all of it: one byte
for each pixel, rows from top to bottom. `size` is its width and height, the same as the wallpaper's own file. `area` is
the part that changed: left, top, width and height. The engine has read the file once it answers.

Every setting of an effect can be changed with `set-properties`. They are called `mural-LAYER-EFFECT-strength` and so on,
with the same numbers as in `paint`, and the names of Mural's `docs/CREATIONS.md`. Colors are texts like `#ffd28c`.

The picture is always all of the wallpaper. `set-display` changes its speed and colors, but where it would be on a screen
isn't in there.

`--capabilities` lists under `creations` the version of Mural's format and the effects this engine knows.
