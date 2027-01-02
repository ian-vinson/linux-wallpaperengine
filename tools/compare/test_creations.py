#!/usr/bin/env python3
"""Check wallpapers made with Mural in a real engine: every effect, painting, the preview for editors, and broken files.

  test_creations.py /path/to/linux-wallpaperengine [--keep DIR]

Runs without a visible window in a private session. The Steam folder is empty for the engine, and so is the assets folder.
"""
import argparse, json, mmap, os, random, signal, struct, subprocess, sys, tempfile, time
from pathlib import Path

import private
from test_monitors import outside
from test_transitions import Control

STEAM = private.HOME / ".local/share/Steam"
SIZE, SMALL = (1600, 900), (800, 450)
LEFT, RIGHT = (100, 250, 700, 650), (900, 250, 1500, 650)  # where sway and waves are painted


def make(folder, **changes):
    """Diagonal stripes of our own, so that every direction shows. The left half sways, the right half has waves."""
    from PIL import Image, ImageDraw
    folder.mkdir(parents=True)
    picture = Image.new("RGB", SIZE)
    picture.putdata([(128 + 110 * ((x + y) % 80 > 39) - 100 * ((x - y) % 110 > 54), 60, 90) for y in range(SIZE[1]) for x in range(SIZE[0])])
    picture.save(folder / "stripes.png", compress_level=1)
    for name, place in (("left", LEFT), ("right", RIGHT)):
        mask = Image.new("L", (800, 450))
        ImageDraw.Draw(mask).rectangle([v // 2 for v in place], fill=255)
        mask.save(folder / f"{name}.png")
    effect = {"strength": 60, "speed": 100, "waves": 2, "direction": 0}
    data = {"mural-format": 2, "id": "0c7e5c0a-7f0f-4c53-9d0e-3f7f0b0a2a11", "name": "Stripes", "age-rating": "Everyone", "type": "scene",
            "size": SIZE, "layers": [{"id": "stripes", "name": "Stripes", "kind": "picture", "file": "stripes.png", "x": 800, "y": 450,
                                      "width": 1600, "height": 900, "effects": [
                                          {"name": "Left", "kind": "sway", "mask": "left.png", **effect},
                                          {"name": "Right", "kind": "waves", "mask": "right.png", **effect}]}], "needs": ["sway", "waves"]}
    (folder / "mural.json").write_text(json.dumps({**data, **changes}))


SETTINGS = {"glow": {"strength": 60, "speed": 200, "pulse": 70, "spread": 40, "colour": "#ffffff"},
            "colour": {"brightness": 100, "contrast": 100, "saturation": 100, "hue": 0, "tint": 0, "colour": "#ff0000"},
            "breathe": {"strength": 100, "speed": 200, "direction": 90}, "flow": {"speed": 200, "direction": 0, "distance": 20}}


def make_kind(folder, kind):
    """A picture that says where every pixel came from: red is how far down it was, green how far to the right."""
    from PIL import Image
    folder.mkdir(parents=True)
    down = Image.linear_gradient("L")
    if kind == "flow":  # something to see move, like the small waves of a river
        chance = random.Random(3)
        across = Image.frombytes("L", (80, 20), chance.randbytes(1600)).resize((1600, 256), Image.Resampling.BICUBIC)
        picture = Image.merge("RGB", (across, across, across))
    elif kind == "glow":
        picture = Image.new("RGB", (1600, 256), (80, 80, 80))
    else:
        picture = Image.merge("RGB", (down.resize((1600, 256)), down.rotate(90).resize((1600, 256)), Image.new("L", (1600, 256), 60)))
    picture.save(folder / "a.png")
    mask = Image.new("L", (1600, 256))
    mask.paste(255, (100, 80, 800, 200))  # as hard as it can be
    mask.save(folder / "m.png")
    (folder / "mural.json").write_text(json.dumps({
        "mural-format": 2, "id": "0c7e5c0a-7f0f-4c53-9d0e-3f7f0b0a2a11", "name": kind, "age-rating": "Everyone", "type": "scene", "size": [1600, 256],
        "layers": [{"id": "a", "name": "a", "kind": "picture", "file": "a.png", "x": 800, "y": 128, "width": 1600, "height": 256,
                    "effects": [{"name": "a", "kind": kind, "mask": "m.png", **SETTINGS[kind]}]}], "needs": [kind]}))


def check_kinds(out, control, preview, say, mask):
    """Glow, Colour, Breathe and Flow, each on a picture where a part is painted."""
    from PIL import Image, ImageChops
    control.ask(cmd="set-preview", size=[1600, 256])
    far = (1100, 0, 1600, 256)  # never painted

    def show(kind):
        answer = control.ask(cmd="set-wallpaper", screen="default", path=str(out / kind))
        time.sleep(0.15)
        return answer["ok"], Image.open(out / kind / "a.png")

    def change(**values):
        control.ask(cmd="set-properties", screen="default", properties={f"mural-0-0-{key}": value for key, value in values.items()})
        time.sleep(0.1)

    def most(a, b, place=None):
        both = ImageChops.difference(a, b)
        return max(high for _, high in (both.crop(place) if place else both).getextrema())

    def series(seconds):
        pictures, end = [], time.monotonic() + seconds
        while time.monotonic() < end:
            pictures.append(preview.picture())
        return pictures

    # glow
    ok, before = show("glow")
    light = [p.getpixel((450, 140))[0] for p in series(3.5)]
    say("glow: pulses, and never gets darker than before", ok and max(light) - min(light) > 30 and min(light) > 80, f"{min(light)} to {max(light)}, before 80")
    now = preview.picture()
    say("glow: lights up what is around, and nothing far away", now.getpixel((90, 140))[0] > 84 and most(now, before, far) == 0, now.getpixel((90, 140))[0])
    change(pulse=0, spread=0)
    now = preview.picture()
    say("glow: steady without pulse", max(most(now, p) for p in series(1)) == 0 and now.getpixel((450, 140))[0] > 110 and now.getpixel((90, 140))[0] == 80)
    change(colour="#ff0000")
    red = preview.picture().getpixel((450, 140))
    say("glow: has its colour", red[0] > red[1] + 20 and red[1] == red[2], red)

    # colour
    ok, before = show("colour")
    say("colour: nothing changes at first", ok and most(preview.picture(), before) <= 1, most(preview.picture(), before))
    for what, values, wanted in (
        ("brightness", {"brightness": 50}, lambda c: [v * 0.5 for v in c]),
        ("contrast", {"contrast": 50}, lambda c: [(v - 127.5) * 0.5 + 127.5 for v in c]),
        ("saturation", {"saturation": 0}, lambda c: [0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2]] * 3),
        ("tint", {"tint": 100}, lambda c: [min(255, 2 * (g := 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2])), *[max(0, 2 * g - 255)] * 2]),
    ):
        change(**{**SETTINGS["colour"], **values})
        now, off = preview.picture(), 0
        for x in range(120, 790, 61):
            for y in range(90, 196, 13):
                off = max(off, *(abs(a - b) for a, b in zip(now.getpixel((x, y)), wanted(before.getpixel((x, y))))))
        say(f"colour: {what} is exact, and only there", off <= 2 and most(now, before, far) <= 1, f"{off:.1f} of 255")
    # the same numbers for the whole wallpaper look the same
    values = {"brightness": 110, "contrast": 90, "saturation": 60, "hue": 70}
    change(**{**SETTINGS["colour"], **values})
    painted = preview.picture()
    change(**SETTINGS["colour"])
    control.ask(cmd="set-display", screen="default", display=values)
    time.sleep(0.15)
    off = most(painted, preview.picture(), (110, 90, 790, 190))
    control.ask(cmd="set-display", screen="default", display={})
    say("colour: the same as in the options of wallpapers", off <= 3, f"{off} of 255")

    # breathe: red says from how far up a pixel came. Going down it has to rise all the time, without large steps
    ok, before = show("breathe")
    pictures, highest = series(2.2), 0
    folded = torn = 0
    for picture in pictures:
        highest = max(highest, picture.getpixel((450, 140))[0] - before.getpixel((450, 140))[0])
    for picture in (max(pictures, key=lambda p: p.getpixel((450, 140))[0]), pictures[0], pictures[len(pictures) // 2]):
        for x in range(60, 860, 3):
            column = picture.getchannel(0).crop((x, 0, x + 1, 256)).tobytes()
            steps = [b - a for a, b in zip(column, column[1:])]
            folded, torn = min(folded, *steps), max(torn, *steps)
    say("breathe: rises", ok and 12 < highest < 22, f"{highest} pixels")
    say("breathe: nothing is folded or torn, with the hardest edge and all strength", folded >= 0 and torn <= 3, f"steps from {folded} to {torn}")
    say("breathe: everything far away stands still", most(preview.picture(), before, far) <= 1)
    change(direction=0)
    way = [p.getpixel((450, 140)) for p in series(1.8)]
    say("breathe: the direction can be changed", max(c[0] for c in way) - 140 < 3 and min(c[1] for c in way) < before.getpixel((450, 140))[1], min(c[1] for c in way))
    mask.write_bytes(bytes(1600 * 256))
    answer = control.ask(cmd="paint", screen="default", layer=0, effect=0, file=str(mask), size=[1600, 256], area=[0, 0, 1600, 256])
    time.sleep(0.1)
    say("breathe: erased, it stands still", answer["ok"] and max(most(p, before) for p in series(1)) <= 1)

    # flow: 64 pixels each time it begins again, which takes 0.5 s, in stripes
    ok, before = show("flow")
    change(speed=100)
    place = (200, 130, 700, 131)
    lines = [p.crop(place).getchannel(0) for p in series(5)]
    steps = [sum(v * n for v, n in enumerate(ImageChops.difference(a, b).histogram())) / 500 for a, b in zip(lines, lines[1:])]
    usual = sorted(steps)[len(steps) // 2]
    say("flow: never jumps, also where it begins again", ok and usual > 0.3 and max(steps) < 4 * usual, f"usually {usual:.1f}, at most {max(steps):.1f}")
    for turn in (0, 180):
        change(direction=turn)
        right = 0
        for _ in range(12):
            a = preview.picture().crop((200, 100, 700, 180)).convert("L")
            time.sleep(0.03)
            b = preview.picture().crop((200, 100, 700, 180)).convert("L")
            fits = {step: sum(v * n for v, n in enumerate(ImageChops.difference(ImageChops.offset(a, step, 0).crop((20, 0, 480, 80)), b.crop((20, 0, 480, 80))).histogram()))
                    for step in range(-12, 13)}
            best = min(fits, key=fits.get)
            right += (best > 0) == (turn == 0) if best else 0
        say(f"flow: runs to {turn} degrees", right >= 9, f"{right} of 12")
    say("flow: everything else stands still", most(preview.picture(), before, far) == 0)
    control.ask(cmd="set-preview", size=SMALL)


class Preview:
    def __init__(self, file):
        with open(file, "r+b") as opened:
            self.memory = mmap.mmap(opened.fileno(), 0, prot=mmap.PROT_READ)

    def count(self):
        return struct.unpack_from("<Q", self.memory)[0]

    def picture(self):
        """The next one that is made from now on"""
        from PIL import Image
        before, deadline = self.count(), time.monotonic() + 3
        while self.count() < before + 2 and time.monotonic() < deadline:
            time.sleep(0.002)
        place = self.count() % 2
        width, height = struct.unpack_from("<2I", self.memory, 8 + 8 * place)
        start = 4096 + place * 3840 * 2160 * 4
        return Image.frombytes("RGB", (width, height), self.memory[start:start + 4 * width * height], "raw", "BGRX")


def inside(job):
    from PIL import Image, ImageChops
    out, run = Path(job["out"]), Path(job["run"])

    def start(folder, name):
        socket, file = run / f"{name}.sock", run / f"{name}.preview"
        log = open(out / f"{name}.log", "wb")
        engine = subprocess.Popen(
            ["bwrap", "--dev-bind", "/", "/", "--tmpfs", str(STEAM), "--", job["cmd"][0], "--silent", "--noautomute", "--no-audio-processing",
             "--assets-dir", str(out / "nothing"), "--fps", "60", "--control-socket", str(socket), "--window", "0x0x16x16", "--window-hidden",
             "--preview-file", str(file), str(folder)], stdout=log, stderr=log, start_new_session=True)
        return engine, socket, file

    def stop(engine):
        if engine.poll() is None:
            os.killpg(engine.pid, signal.SIGTERM)
            try:
                return engine.wait(8)
            except subprocess.TimeoutExpired:
                os.killpg(engine.pid, signal.SIGKILL)
        return engine.poll()

    results = []
    say = lambda what, fine, more="": results.append([what, bool(fine), str(more)])
    engine, socket, file = start(out / "good", "good")
    try:
        deadline = time.monotonic() + 20
        while not (socket.exists() and file.exists()) and engine.poll() is None and time.monotonic() < deadline:
            time.sleep(0.05)
        control = Control(socket)
        while not control.ask(cmd="status")["ready"] and time.monotonic() < deadline:
            time.sleep(0.05)
        say("the size can be chosen", control.ask(cmd="set-preview", size=SMALL)["ok"] and not control.ask(cmd="set-preview", size=[9000, 10])["ok"])
        preview = Preview(file)
        time.sleep(0.3)
        say("and the picture has it", preview.picture().size == SMALL, preview.picture().size)
        began, count = time.monotonic(), preview.count()
        time.sleep(2)
        rate = (preview.count() - count) / (time.monotonic() - began)
        say("60 pictures a second", 57 < rate < 63, f"{rate:.1f}")

        half = lambda place: tuple(v // 2 for v in place)
        everywhere = half((0, 0, *SIZE))

        def moves(place, seconds=1.2):
            """Percent of a place that ever changes"""
            shots, change = [], None
            for _ in range(6):
                shots.append(preview.picture().crop(place))
                time.sleep(seconds / 6)
            for shot in shots[1:]:
                part = ImageChops.difference(shots[0], shot).convert("L").point(lambda v: 255 * (v > 12))
                change = ImageChops.lighter(change, part) if change else part
            return 100 * change.histogram()[255] / (change.width * change.height)

        sways, waves, still = moves(half(LEFT)), moves(half(RIGHT)), moves((0, 340, 800, 450))
        say("what was painted moves", sways > 10 and waves > 10, f"sway {sways:.0f} %, waves {waves:.0f} %")
        say("the rest stands still", still == 0, f"{still:.2f} %")
        wanted = Image.open(out / "good/stripes.png").resize(SMALL, Image.Resampling.BOX).crop((0, 340, 800, 450))
        off = ImageChops.difference(preview.picture().crop((0, 340, 800, 450)), wanted).convert("L").histogram()
        say("and looks like the picture", sum(off[40:]) < 0.01 * sum(off), f"{100 * sum(off[40:]) / sum(off):.2f} % differ")
        preview.picture().save(out / "good.png")

        # settings, while it goes on
        for number in (0, 1):
            control.ask(cmd="set-properties", screen="default", properties={f"mural-0-{number}-strength": 0})
        time.sleep(0.1)
        say("strength 0 is still", moves(everywhere) == 0)
        for number in (0, 1):
            control.ask(cmd="set-properties", screen="default", properties={f"mural-0-{number}-strength": 60})
        # painting: everything erased, then a place that was never painted
        grey = bytearray(800 * 450)
        mask = run / "mask"
        for number in (0, 1):
            mask.write_bytes(grey)
            control.ask(cmd="paint", screen="default", layer=0, effect=number, file=str(mask), size=[800, 450], area=[0, 0, 800, 450])
        time.sleep(0.1)
        say("erased, nothing moves", moves(everywhere) == 0)
        for y in range(350, 440):
            grey[y * 800 + 50:y * 800 + 250] = b"\xff" * 200
        mask.write_bytes(grey)
        answer = control.ask(cmd="paint", screen="default", layer=0, effect=0, file=str(mask), size=[800, 450], area=[50, 350, 200, 90])
        time.sleep(0.1)
        new, rest = moves((60, 360, 240, 430)), moves((300, 0, 800, 450))
        say("painted, it moves there and only there", answer["ok"] and new > 10 and rest == 0, f"{new:.0f} % and {rest:.2f} %")
        bad = [dict(effect=7), dict(layer=3), dict(size=[10, 10]), dict(area=[700, 0, 200, 10]), dict(area=[-1, 0, 5, 5]), dict(file="/nowhere")]
        right = dict(screen="default", layer=0, effect=0, file=str(mask), size=[800, 450], area=[0, 0, 10, 10])
        say("wrong requests are refused", not any(control.ask(cmd="paint", **{**right, **b}).get("ok") for b in bad) and control.ask(cmd="status")["ok"])

        # which way waves run: the crests are where the light is
        shaded = out / "grey"
        answer = control.ask(cmd="set-wallpaper", screen="default", path=str(shaded))
        say("another one can be loaded", answer["ok"], answer.get("error", ""))
        for turn, (dx, dy) in {0: (1, 0), 90: (0, -1), 180: (-1, 0), 270: (0, 1)}.items():
            control.ask(cmd="set-properties", screen="default", properties={"mural-0-0-direction": turn})
            time.sleep(0.2)
            a = preview.picture().convert("L")
            time.sleep(0.06)
            b = preview.picture().convert("L")
            inner = (100, 100, 700, 350)
            fits = {}
            for step in range(-6, 7):
                if step:
                    moved = ImageChops.offset(a, step * (dx or 0), step * (dy or 0)).crop(inner)
                    fits[step] = sum(v * n for v, n in enumerate(ImageChops.difference(moved, b.crop(inner)).histogram()))
            best = min(fits, key=fits.get)
            say(f"waves run to {turn} degrees", best > 0, f"{best} pixels")
        check_kinds(out, control, preview, say, mask)
        control.ask(cmd="set-wallpaper", screen="default", path=str(shaded))
        time.sleep(0.2)
        place = 4096 + preview.count() % 2 * 3840 * 2160 * 4
        say("the picture is solid", set(preview.memory[place + 3:place + 4 * 800 * 450:4]) == {255})
        before, began = preview.count(), time.monotonic()
        while time.monotonic() < began + 3:
            control.ask(cmd="paint", screen="default", layer=0, effect=0, file=str(mask), size=[64, 36], area=[0, 0, 64, 36])
        rate = (preview.count() - before) / (time.monotonic() - began)
        say("60 pictures a second, also while painting", rate > 58, f"({rate:.1f})")

        # the same folder with another picture and another mask, the way an editor saves it
        again = json.loads((shaded / "mural.json").read_text())
        again["layers"][0]["effects"][0]["strength"] = 0
        (shaded / "mural.json").write_text(json.dumps(again))
        Image.new("RGB", SIZE, (200, 40, 40)).save(shaded / "stripes.png")
        control.ask(cmd="set-wallpaper", screen="default", path=str(shaded))
        found = preview.picture().getpixel((400, 225))
        say("saved again, the new picture is shown", found == (200, 40, 40), found)
        again["layers"][0]["effects"][0]["strength"] = 100
        (shaded / "mural.json").write_text(json.dumps(again))
        for shade, wanted in ((0, False), (255, True)):
            # painting changes what the engine has, and saving the file: whatever was last counts
            mask.write_bytes(bytes([255 - shade]) * 64 * 36)
            control.ask(cmd="paint", screen="default", layer=0, effect=0, file=str(mask), size=[64, 36], area=[0, 0, 64, 36])
            Image.new("L", (64, 36), shade).save(shaded / "all.png")
            control.ask(cmd="set-wallpaper", screen="default", path=str(shaded))
            moving = moves(everywhere)
            say(f"saved again, the mask of {shade} counts", (moving > 1) == wanted, f"{moving:.0f} %")
        steam = next(p for p in Path("/proc").glob("[0-9]*") if str(out / "good").encode() in (p / "cmdline").read_bytes()
                     and os.readlink(p / "exe") == job["cmd"][0]) / "root" / str(STEAM)[1:]
        say("without Steam and assets", not list(steam.iterdir()) and not list((out / "nothing").iterdir()))
    finally:
        stop(engine)
    # broken ones end with a reason, and a page beside them is never opened
    for name in ("code", "cut", "page"):
        engine, *_ = start(out / name, name)
        try:
            code = engine.wait(15)
        except subprocess.TimeoutExpired:
            code = None
        stop(engine)
        said = "can't be used" in (out / f"{name}.log").read_text(errors="replace")
        say(f"broken ({name}): refused", code not in (None, 0) and code > 0 and said, code)
    (out / "results.json").write_text(json.dumps(results))


def main():
    if sys.argv[1:2] == ["--inside"]:
        private.check()
        return inside(json.loads(Path(sys.argv[2]).read_text()))
    from PIL import Image
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("engine", type=Path)
    parser.add_argument("--keep", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="lwe-creations-") as temporary:
        root = (args.keep or Path(temporary) / "pictures").resolve()
        (root / "nothing").mkdir(parents=True)
        make(root / "good")
        make(root / "grey")
        Image.new("RGB", SIZE, (128, 128, 128)).save(root / "grey/stripes.png")
        data = json.loads((root / "grey/mural.json").read_text())
        data["layers"][0]["effects"] = [{**data["layers"][0]["effects"][1], "strength": 100, "waves": 1, "mask": "all.png"}]
        Image.new("L", (64, 36), 255).save(root / "grey/all.png")
        (root / "grey/mural.json").write_text(json.dumps(data))
        for kind in SETTINGS:
            make_kind(root / kind, kind)
        make(root / "code", layers=[{"id": "a", "name": "a", "kind": "script", "code": "1"}])
        make(root / "cut")
        (root / "cut/stripes.png").write_bytes((root / "cut/stripes.png").read_bytes()[:20])
        make(root / "page", type="web", file="index.html")
        (root / "page/index.html").write_text("<body style='background:red'>")
        outside(args.engine.resolve(), root, __file__)
        if not (root / "results.json").exists():
            print((root / "session.log").read_text()[-2500:])
            return 1
        results = json.loads((root / "results.json").read_text())
        for what, fine, more in results:
            print(f"{what}: {'ok' if fine else 'WRONG'}{f' ({more})' if more else ''}")
    return 0 if all(fine for _, fine, _ in results) else 1


if __name__ == "__main__":
    sys.exit(main())
