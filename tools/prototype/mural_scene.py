#!/usr/bin/env python3
"""Turns a version 2 mural.json into what the engine reads. Throwaway, see README.md.

  mural_scene.py example FOLDER      makes the example: two picture layers, one painted sway, one snow
  mural_scene.py convert FOLDER OUT  writes the engine's files for it

The real one should make the engine's objects directly, without writing any files.
"""
import json
import math
import random
import struct
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter

SHADERS = Path(__file__).resolve().parent / "shaders"
GENERAL = {"ambientcolor": "1 1 1", "skylightcolor": "1 1 1", "clearenabled": True, "nearz": 0.01, "farz": 100.0,
           "fov": 50.0, "bloom": False, "cameraparallax": False, "camerashake": False}


def texture(picture):
    """A picture the way the engine's loader wants it, one byte for each pixel if it's a mask"""
    kind = 9 if picture.mode == "L" else 0
    data, (width, height) = (picture if kind else picture.convert("RGBA")).tobytes(), picture.size
    return (b"TEXV0005\0TEXI0001\0" + struct.pack("<7i", kind, 2, width, height, width, height, 0) + b"TEXB0003\0"
            + struct.pack("<8i", 1, -1, 1, width, height, 0, 0, len(data)) + data)


def material(shader, blending, textures):
    return {"passes": [{"shader": f"mural/{shader}", "blending": blending, "cullmode": "nocull", "depthtest": "disabled",
                        "depthwrite": "disabled", "textures": textures}]}


def convert(folder, out, show=False, without=()):
    """without: kinds of layers to leave out. show: mark what was painted"""
    made = json.loads((folder / "mural.json").read_text())
    width, height = made["size"]
    files, objects = {}, []
    for file in SHADERS.iterdir():
        files[f"shaders/mural/{file.name}"] = file.read_bytes()
    for number, layer in enumerate(made["layers"], 1):
        if layer["kind"] in without or not layer.get("visible", True):
            continue
        base = {"id": number * 100, "name": layer["name"]}
        if layer["kind"] == "picture":
            with Image.open(folder / layer["file"]) as picture:
                files[f"materials/{number}.tex"] = texture(picture)
            files[f"materials/{number}.json"] = material("picture", "translucent", [str(number)])
            files[f"models/{number}.json"] = {"material": f"materials/{number}.json"}
            effects = []
            for index, effect in enumerate(layer.get("effects", []), 1):
                name = f"{number}-{index}"
                with Image.open(folder / effect["mask"]) as mask:
                    files[f"materials/mask-{name}.tex"] = texture(mask.convert("L"))
                turn, reach = math.radians(effect["direction"]), effect["strength"] / 100 * 0.03
                files[f"effects/{name}.json"] = {"name": name, "passes": [
                    {"material": f"materials/{name}.json", "bind": [{"name": "previous", "index": 0}]}]}
                files[f"materials/{name}.json"] = material(effect["kind"], "normal", [None, f"mask-{name}"])
                effects.append({"id": number * 100 + index, "name": name, "file": f"effects/{name}.json", "passes": [{
                    "id": number * 100 + 50 + index, "textures": [None, f"mask-{name}"], "constantshadervalues": {
                        "reach": f"{reach * math.cos(turn)} {reach * math.sin(turn) * width / height}",
                        "speed": effect["speed"] / 100 * 2, "waves": effect["waves"], "show": float(show)}}]})
            objects.append({**base, "image": f"models/{number}.json", "size": f"{layer['width']} {layer['height']}",
                            "origin": f"{layer['x']} {height - layer['y']} 0", "effects": effects})
        else:
            amount, size, speed = (layer[key] / 100 for key in ("amount", "size", "speed"))
            life, fall = 1.25 * height / (190 * speed), 190 * speed
            count = round(400 * amount)
            files["materials/flake.tex"] = texture(flake())
            files["materials/flake.json"] = material("particle", "translucent", ["flake"])
            files[f"particles/{number}.json"] = {
                "material": "materials/flake.json", "maxcount": count, "starttime": math.ceil(life),
                "emitter": [{"id": 1, "name": "boxrandom", "rate": count / life, "directions": "1 1 0", "origin": "0 0 0",
                             "distancemin": "0 0 0", "distancemax": f"{width * 0.6} 20 0"}],
                "initializer": [
                    {"id": 2, "name": "lifetimerandom", "min": life, "max": life},
                    {"id": 3, "name": "sizerandom", "min": 10 * size, "max": 44 * size, "exponent": 2},
                    {"id": 4, "name": "alpharandom", "min": 0.35, "max": 0.95},
                    {"id": 5, "name": "colorrandom", "min": "255 255 255", "max": "255 255 255"},
                    {"id": 6, "name": "velocityrandom", "min": f"{layer['wind'] - 25} {-1.2 * fall} 0",
                     "max": f"{layer['wind'] + 25} {-0.8 * fall} 0"}],
                "operator": [{"id": 7, "name": "movement", "gravity": "0 0 0", "drag": 0},
                             {"id": 8, "name": "oscillateposition", "frequencymin": 0.2, "frequencymax": 0.6,
                              "scalemin": 10, "scalemax": 30, "mask": "1 0 0"}],
                "renderer": [{"id": 9, "name": "sprite"}]}
            objects.append({**base, "particle": f"particles/{number}.json", "origin": f"{width / 2} {height + 30} 0"})
    color = " ".join(str(int(made["background"][i:i + 2], 16) / 255) for i in (1, 3, 5))
    files["project.json"] = {"file": "scene.json", "type": "scene", "title": made["name"], "general": {"properties": {}}}
    files["scene.json"] = {"version": 1, "camera": {"eye": "0 0 0", "center": "0 0 -1", "up": "0 1 0"}, "objects": objects,
                           "general": {**GENERAL, "clearcolor": color,
                                       "orthogonalprojection": {"width": width, "height": height}}}
    for name, data in files.items():
        (out / name).parent.mkdir(parents=True, exist_ok=True)
        (out / name).write_bytes(data if isinstance(data, bytes) else json.dumps(data).encode())


def flake(size=64):
    """Round, and softer towards its edge"""
    made = Image.new("RGBA", (size, size))
    made.putdata([(255, 255, 255, round(255 * max(0, 1 - math.hypot(x - size / 2 + .5, y - size / 2 + .5) * 2 / size) ** 0.7))
                  for y in range(size) for x in range(size)])
    return made


def hills(width, height):
    """An evening with a moon and three rows of hills"""
    small = Image.new("RGB", (1, 256))
    small.putdata([tuple(round(a + (b - a) * (y / 255) ** 1.4) for a, b in zip((18, 26, 62), (236, 150, 120))) for y in range(256)])
    sky = small.resize((width, height), Image.Resampling.BICUBIC)
    draw, chance = ImageDraw.Draw(sky), random.Random(4)
    for _ in range(260):
        x, y, r = chance.randrange(width), chance.randrange(height // 2), chance.choice((1, 2, 2, 3))
        draw.ellipse((x - r, y - r, x + r, y + r), fill=(225, 228, 250))
    draw.ellipse((width * .68, height * .13, width * .68 + height * .15, height * .28), fill=(252, 240, 214))
    for level, tone, rough in ((.60, (112, 88, 128), 1.0), (.70, (70, 64, 108), 1.7), (.82, (218, 224, 242), 0.7)):
        line = [(x, height * (level + .045 * math.sin(x / width * 7 * rough + level * 40) + .02 * math.sin(x / width * 23 * rough)))
                for x in range(0, width + 8, 8)]
        draw.polygon([(0, height), *line, (width, height)], fill=tone)
    return sky


def trees(width, height):
    """Three firs and what was painted on them, more at the top than at the trunk"""
    picture, mask = Image.new("RGBA", (width, height)), Image.new("L", (width, height))
    draw, paint = ImageDraw.Draw(picture), ImageDraw.Draw(mask)
    for middle, foot, tall, tone in ((.13, .97, .68, (22, 52, 58)), (.29, .99, .48, (28, 64, 66)), (.88, .98, .78, (18, 44, 52))):
        x, y, h = middle * width, foot * height, tall * height
        draw.rectangle((x - h * .022, y - h * .12, x + h * .022, y), fill=(58, 42, 40, 255))
        for step in range(7):
            top, wide = y - h + step * h * .115, h * (.07 + step * .032)
            points = [(x, top), (x + wide, top + h * .2), (x, top + h * .165), (x - wide, top + h * .2)]
            draw.polygon(points, fill=tuple(c + step * 3 for c in tone) + (255,))
            draw.polygon([(x, top), (x - wide, top + h * .2), (x - wide * .45, top + h * .15)], fill=(232, 238, 250, 255))
        for step in range(40):
            part = step / 40
            paint.rectangle((x - h * .32, y - h * 1.04 + part * h * .9, x + h * .32, y - h * 1.04 + (part + .03) * h * .9),
                            fill=round(255 * (1 - part)))
    return picture, mask.resize((width // 2, height // 2)).filter(ImageFilter.GaussianBlur(12))


def example(folder, width=3840, height=2160):
    folder.mkdir(parents=True)
    hills(width, height).save(folder / "hills.png", compress_level=1)
    picture, mask = trees(width, height)
    picture.save(folder / "trees.png", compress_level=1)
    mask.save(folder / "trees-sway.png", compress_level=1)
    place = {"x": width / 2, "y": height / 2, "width": width, "height": height}
    (folder / "mural.json").write_text(json.dumps({
        "mural-format": 2, "id": "0c7e5c0a-7f0f-4c53-9d0e-3f7f0b0a2a11", "name": "Snowy Evening", "creator": "Mira",
        "tags": ["Nature", "Winter"], "age-rating": "Everyone", "type": "scene", "size": [width, height],
        "background": "#0b1020", "layers": [
            {"id": "hills", "name": "Hills", "kind": "picture", "file": "hills.png", **place},
            {"id": "trees", "name": "Trees", "kind": "picture", "file": "trees.png", **place, "effects": [
                {"kind": "sway", "mask": "trees-sway.png", "strength": 40, "speed": 60, "waves": 1.5, "direction": 0}]},
            {"id": "snow", "name": "Snow", "kind": "particles", "preset": "snow", "amount": 100, "size": 100, "speed": 100,
             "wind": 20}],
        "needs": ["layers", "sway", "particles"]}, indent=2))


if __name__ == "__main__":
    what, *folders = sys.argv[1:]
    {"example": example, "convert": convert}[what](*map(Path, folders))
