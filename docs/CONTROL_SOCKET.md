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
| `options` | Every command line option |
| `choices` | The values allowed for some of the options |

An engine without this option doesn't print JSON.

## Requests

| `cmd` | Fields | What it does |
|---|---|---|
| `status` | | Answers with `protocol` (1), `commands`, `screens` (name and wallpaper path of each, also while a monitor is off), `active` (the ones that are on), `playback` (`paused`, `volume`, `muted` and `fps`) and `ready` (the wallpapers are being drawn) |
| `set-wallpaper` | `screen`, `path`, optional `properties` and `scaling` | Replaces the wallpaper. Properties and scaling that aren't given go back to their defaults. The answer comes once the new wallpaper is loaded |
| `set-properties` | `screen`, `properties` | Changes properties of the wallpaper that's already there |
| `set-playback` | optional `paused`, `volume` (0 to 100), `muted` and `fps` (0 for no limit) | Changes what is given, for all screens, and leaves the rest. While paused the last picture stays, there is no sound, and animations go on from the same place later. A new wallpaper or monitor is still drawn for a second. Web wallpapers only know sound on and off |
| `pointer` | `screen`, `x`, `y`, optional `left` and `right` | Moves the pointer. `x` and `y` go from 0 to 1, starting at the top left corner; `left` and `right` are true while the button is down. No answer |
| `subscribe` | | Answers with `connected`, and from then on sends the events below on this connection |

`scaling` is `default`, `stretch`, `fit` or `fill`.

## Events

An event has an `event` instead of `ok`.

| `event` | Fields | When |
|---|---|---|
| `connected` | `connected`: `x`, `y`, `width` and `height` of every monitor by name, with or without a wallpaper | A monitor comes, goes, moves or changes size (Wayland only) |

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
