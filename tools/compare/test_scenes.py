#!/usr/bin/env python3
"""Draws a few small scenes made here and checks the colours at a few places.

  test_scenes.py /path/to/linux-wallpaperengine [--keep DIR]

"flat" has a camera that two scripts move, "deep" is a 3D scene with things in front of each other and "hidden" has
layers that start hidden, are used by another layer or have no size. "moved" has the mouse a quarter from the left,
with the places measured in recordings of the real Wallpaper Engine, and "sized" takes its size from its layer, "zoomed"
has a zoom of its own and one of a camera, and "shaken" stands still where the camera shake starts. "particles" has
systems with a start time, a color, children, a rope and a trail, "chance" has the defaults and exponent measured for
particle initializers, and "attracting" the defaults of the operator that pulls particles to points. "scripted" has scripts on the settings of the scene,
"glowing" a glow that a script switches on, with the brightness measured in a recording, "started" dots that are there
before a script changes their size, "answering" a square for
everything scripts have to find, "layered" the colors of layers with effects, "switched" effects that come and go and lenient shaders, "placed" what
shaders are told about settings and places, "buffered" effects with framebuffers of their own, "unfolded" effects of puppets, and "written" the colors of texts. "timed" has the events of
animations and timelines that share their pace. "paged" is a web page
with a square for everything pages are given. "spatial" is a 3D scene seen along the path of a camera, with fog, a particle
and things that are drawn from back to front, with the rules measured in the real program. "turned" has layers that
aren't seen from the front, "bright" the glow of HDR, "overbright" what shaders get then, "shadowed" a shadow and "beaming" a lamp whose light can be seen,
all with places and colors from recordings of the real one. "reduced" and "dimmed" are drawn with lower quality settings. Like capture.py this needs KWin and the files of an installed Wallpaper Engine, and
never touches the real desktop.
"""
import argparse
import json
import math
import struct
import subprocess
import sys
import tempfile
import wave
from pathlib import Path

from PIL import Image

RED, GREEN, BLUE, GREY = (255, 0, 0), (0, 255, 0), (0, 0, 255), (51, 51, 51)

GENERAL = {"ambientcolor": "1 1 1", "skylightcolor": "1 1 1", "clearcolor": "0.2 0.2 0.2", "clearenabled": True,
           "nearz": 0.01, "farz": 100.0, "fov": 50.0, "bloom": False, "cameraparallax": False, "camerashake": False}

# the options are a text that looks like a vector, and the first frame must have taken some time
PLACE = """
export var scriptProperties = createScriptProperties().addText({ name: 'place', label: '', value: '' }).finish();
export function init() {
    const place = scriptProperties.place.split(',');
    shared.place = new Vec3(Number(place[0]), Number(place[1]), 0);
    shared.steady = 0;
}
export function update() {
    shared.steady += engine.frametime / engine.frametime;
    const effect = thisScene.getLayer('Square').getEffect('Hidden');
    if (effect.visible && shared.steady > 0) effect.getMaterial().alpha = 1;
}
"""
CAMERA = "export function update() { return shared.place; }"
# doesn't return anything, so the layer has to stay where it is until this moves it
SQUARE = """
export function applyUserProperties() {
    const place = new Vec2(thisLayer.origin);
    thisLayer.origin = new Vec3(place.x + 100, place.y, 0);
}
"""
# the default color has no spaces on purpose
VERTEX = b"""
uniform mat4 g_ModelViewProjectionMatrix;
attribute vec3 a_Position;
attribute vec2 a_TexCoord;
varying vec2 v_TexCoord;
void main() {
    gl_Position = mul(vec4(a_Position, 1.0), g_ModelViewProjectionMatrix);
    v_TexCoord = a_TexCoord;
}
"""
FRAGMENT = b"""
varying vec2 v_TexCoord;
uniform sampler2D g_Texture0; // {"material":"framebuffer","label":"ui_editor_properties_framebuffer","hidden":true}
uniform float u_alpha; // {"material":"alpha","default":0,"range":[0,1]}
uniform vec3 u_tint; // {"material":"tint","type":"color","default":"1,1,1"}
void main() {
    gl_FragColor = texSample2D(g_Texture0, v_TexCoord) * vec4(u_tint, u_alpha);
}
"""

BORROW = b"""
varying vec2 v_TexCoord;
uniform sampler2D g_Texture0; // {"material":"framebuffer","label":"ui_editor_properties_framebuffer","hidden":true}
uniform sampler2D g_Texture1; // {"material":"picture","label":"picture"}
void main() {
    gl_FragColor = texSample2D(g_Texture1, v_TexCoord);
}
"""


def model(materials, corners, normal):
    """A square in the format of the editor for every material, see MdlvMeshParser.h"""
    materials = [materials] if isinstance(materials, str) else materials
    vertices = b"".join(struct.pack("<12f", *corner, *normal, 1, 0, 0, 1, 0, 0) for corner in corners)
    indices = struct.pack("<6H", 0, 1, 2, 0, 2, 3)
    return b"MDLV0023\0" + struct.pack("<3I", 15, 1, len(materials)) + b"".join(
        material.encode() + b"\0" + struct.pack("<I6f", 0, *[0] * 6) + struct.pack("<2I", 15, len(vertices)) + vertices
        + struct.pack("<I", len(indices)) + indices + bytes(6) for material in materials)


def save(folder, scene, files=()):
    folder.mkdir(parents=True)
    project = {"file": "scene.json", "type": "scene", "title": folder.name, "general": {"properties": {}}}
    for name, data in (("project.json", project), ("scene.json", scene), *files):
        (folder / name).parent.mkdir(parents=True, exist_ok=True)
        (folder / name).write_bytes(data if isinstance(data, bytes) else json.dumps(data).encode())


def flat(folder):
    """The red square is up and to the right. The camera is on it and twice as close, so it fills the middle."""
    save(folder, {
        "version": 1, "general": {**GENERAL, "orthogonalprojection": {"width": 640, "height": 360}},
        # the editor stores where it was looking at, this must not matter
        "camera": {"eye": "50 80 0", "center": "50 80 -1", "up": "0 1 0"},
        "objects": [
            {"id": 1, "name": "Group", "origin": {"value": "0 0 0", "script": PLACE,
                                                  "scriptproperties": {"place": "100, 100, 0"}}},
            {"id": 2, "name": "Square", "image": "models/util/solidlayer.json", "color": "1 0 0", "size": "100 100",
             "origin": {"value": "320 280 0", "script": SQUARE},
             "effects": [{"id": 3, "name": "Hidden", "file": "effects/hidden/effect.json",
                          "passes": [{"id": 4, "constantshadervalues": {"alpha": 0.0}}]}]},
            {"id": 5, "name": "Camera", "camera": "default", "zoom": 2.0,
             "origin": {"value": "0 0 0", "script": CAMERA}},
        ],
    }, [("effects/hidden/effect.json", {"name": "Hidden", "version": 1, "passes": [
            {"material": "materials/effects/hidden.json", "bind": [{"name": "previous", "index": 0}]}]}),
        ("materials/effects/hidden.json", {"passes": [{"shader": "effects/hidden", "blending": "normal",
            "cullmode": "nocull", "depthtest": "disabled", "depthwrite": "disabled"}]}),
        ("shaders/effects/hidden.vert", VERTEX), ("shaders/effects/hidden.frag", FRAGMENT)])
    return {(640, 360): RED, (460, 360): RED, (820, 540): RED, (420, 360): GREY, (640, 580): GREY}


def deep(folder):
    """A small red square above the middle in front of a blue one, which is drawn later. The green one faces away."""
    def square(x):
        return [(-x, -x, 0), (x, -x, 0), (x, x, 0), (-x, x, 0)]

    def material(color):
        return {"passes": [{"shader": "generic4", "blending": "normal", "cullmode": "normal", "depthtest": "enabled",
                            "depthwrite": "enabled", "textures": [None], "constantshadervalues": {"color": color}}]}

    save(folder, {
        "version": 1, "general": {**GENERAL, "orthogonalprojection": None},
        "camera": {"eye": "0 0 5", "center": "0 0 0", "up": "0 1 0"},
        "objects": [
            {"id": 1, "name": "Group", "origin": "0 0.5 1"},
            {"id": 2, "name": "Red", "model": "models/red.mdl", "parent": 1, "origin": "0 0 0"},
            {"id": 3, "name": "Blue", "model": "models/blue.mdl", "origin": "0 0 0"},
            {"id": 4, "name": "Green", "model": "models/green.mdl", "origin": "0 0 2"},
        ],
    }, [("models/red.mdl", model("materials/red.json", square(0.3), (0, 0, 1))),
        ("models/blue.mdl", model("materials/blue.json", square(1.2), (0, 0, 1))),
        ("models/green.mdl", model("materials/green.json", square(1.2)[::-1], (0, 0, -1))),
        ("materials/red.json", material("1 0 0")), ("materials/blue.json", material("0 0 1")),
        ("materials/green.json", material("0 1 0"))])
    return {(640, 265): RED, (640, 455): BLUE, (640, 360): BLUE, (300, 360): GREY}


def hidden(folder):
    """Left: shown by a script. Middle: takes its picture from a hidden layer. The white one without size is nowhere."""
    show = "export function update() { thisScene.getLayer('Shown').visible = true; }"
    solid = {"image": "models/util/solidlayer.json", "size": "100 100"}
    borrow = {"passes": [{"shader": "effects/borrow", "blending": "normal", "cullmode": "nocull", "depthtest": "disabled",
                          "depthwrite": "disabled"}]}
    save(folder, {
        "version": 1, "general": {**GENERAL, "orthogonalprojection": {"width": 640, "height": 360}},
        "camera": {"eye": "0 0 0", "center": "0 0 -1", "up": "0 1 0"},
        "objects": [
            {"id": 1, "name": "Group", "origin": {"value": "0 0 0", "script": show}},
            {**solid, "id": 2, "name": "Empty", "size": "0 0", "origin": "320 180 0"},
            {**solid, "id": 3, "name": "Shown", "color": "1 0 0", "origin": "120 180 0", "visible": False},
            {**solid, "id": 4, "name": "Source", "color": "0 1 0", "origin": "520 180 0", "visible": False},
            {**solid, "id": 5, "name": "Borrower", "color": "0 0 1", "origin": "320 180 0", "dependencies": [4],
             "effects": [{"id": 6, "name": "Borrow", "file": "effects/borrow/effect.json",
                          "passes": [{"id": 7, "textures": [None, "_rt_imageLayerComposite_4_a"]}]}]},
        ],
    }, [("effects/borrow/effect.json", {"name": "Borrow", "version": 1, "passes": [
            {"material": "materials/effects/borrow.json", "bind": [{"name": "previous", "index": 0}]}]}),
        ("materials/effects/borrow.json", borrow), ("shaders/effects/borrow.vert", VERTEX),
        ("shaders/effects/borrow.frag", BORROW)])
    return {(240, 360): RED, (640, 360): GREEN, (1040, 360): GREY, (640, 60): GREY}


def moved(folder):
    """The mouse is 320 left of the middle: layers go 0.1 or 1 times their distance from it, on top of where they were"""
    solid = {"image": "models/util/solidlayer.json", "size": "40 40"}
    keep = {"passes": [{"shader": "effects/hidden", "blending": "normal", "cullmode": "nocull", "depthtest": "disabled",
                        "depthwrite": "disabled"}]}
    corners = [(-20, -20, 0), (20, -20, 0), (20, 20, 0), (-20, 20, 0)]
    save(folder, {
        "version": 1,
        "general": {**GENERAL, "farz": 1000.0, "orthogonalprojection": {"width": 1280, "height": 720}, "cameraparallax": True,
                    "cameraparallaxamount": 1.0, "cameraparallaxdelay": 0.0, "cameraparallaxmouseinfluence": 1.0},
        "camera": {"eye": "0 0 0", "center": "0 0 -1", "up": "0 1 0"},
        "objects": [
            {**solid, "id": 1, "name": "Still", "color": "1 0 0", "origin": "100 360 0", "parallaxDepth": "0 0"},
            {**solid, "id": 2, "name": "Some", "color": "0 1 0", "origin": "900 360 0", "parallaxDepth": "0.1 0.1"},
            {**solid, "id": 3, "name": "Not set, so 1", "color": "0 0 1", "origin": "400 360 0"},
            # turned by a quarter, so its child is above it
            {"id": 4, "name": "Group", "origin": "300 360 0", "angles": "0 0 1.5707963", "parallaxDepth": "0.1 0"},
            {**solid, "id": 5, "name": "Child", "color": "1 0 0", "origin": "200 0 0", "parent": 4, "parallaxDepth": "0.5 0.5"},
            {"id": 6, "name": "Model", "model": "models/flat.mdl", "origin": "1100 100 -100", "parallaxDepth": "0 0"},
            # the name of its own buffer means the picture so far, whichever of the two that is
            {**solid, "id": 7, "name": "Own", "color": "0 1 0", "origin": "100 100 0", "parallaxDepth": "0 0", "effects": [
                {"id": 8, "name": "Keep", "file": "effects/keep/effect.json", "passes": [
                    {"id": 9, "constantshadervalues": {"alpha": 1.0}, "textures": ["_rt_imageLayerComposite_7_b"]}]}]},
        ],
    }, [("models/flat.mdl", model("materials/flat.json", corners, (0, 0, 1))),
        ("materials/flat.json", {"passes": [{"shader": "generic4", "blending": "normal", "cullmode": "normal",
            "depthtest": "enabled", "depthwrite": "enabled", "textures": [None], "constantshadervalues": {"color": "0 0 1"}}]}),
        ("effects/keep/effect.json", {"name": "Keep", "version": 1, "passes": [{"material": "materials/effects/keep.json"}]}),
        ("materials/effects/keep.json", keep), ("shaders/effects/hidden.vert", VERTEX), ("shaders/effects/hidden.frag", FRAGMENT)])
    return {(100, 360): RED, (958, 360): GREEN, (900, 360): GREY, (480, 360): BLUE, (298, 160): RED, (1100, 620): BLUE,
            (100, 620): GREEN}


def sized(folder):
    """The layer is the whole scene"""
    save(folder, {
        "version": 1, "general": {**GENERAL, "orthogonalprojection": {"auto": True, "width": None, "height": None}},
        "camera": {"eye": "0 0 0", "center": "0 0 -1", "up": "0 1 0"},
        "objects": [{"id": 1, "name": "All", "image": "models/util/solidlayer.json", "color": "1 0 0", "size": "320 180",
                     "origin": "160 90 0"}],
    })
    return {(20, 20): RED, (1260, 700): RED}


def zoomed(folder):
    """Enlarged by 1.5 * 1.2 around the point the camera looks at, 60 to the right of the middle and 30 above it"""
    solid = {"image": "models/util/solidlayer.json", "size": "40 40", "parallaxDepth": "0 0"}
    save(folder, {
        "version": 1, "general": {**GENERAL, "zoom": 1.5, "orthogonalprojection": {"width": 1280, "height": 720}},
        "camera": {"eye": "0 0 0", "center": "0 0 -1", "up": "0 1 0"},
        "objects": [
            {**solid, "id": 1, "name": "Left", "color": "1 0 0", "origin": "440 460 0"},
            {**solid, "id": 2, "name": "Middle", "color": "0 1 0", "origin": "700 390 0"},
            {"id": 3, "name": "Camera", "camera": "default", "zoom": 1.2, "fov": 50.0, "origin": "60 30 0"},
        ],
    })
    return {(172, 234): RED, (640, 360): GREEN, (674, 360): GREEN, (680, 360): GREY, (440, 260): GREY}


def shaken(folder):
    """At speed 0 the camera stays 1% of the height, times the amplitude, to the right. It takes the parallax with it"""
    solid = {"image": "models/util/solidlayer.json", "size": "40 40"}
    save(folder, {
        "version": 1,
        "general": {**GENERAL, "orthogonalprojection": {"width": 1280, "height": 720}, "camerashake": True,
                    "camerashakeamplitude": 10.0, "camerashakespeed": 0.0, "camerashakeroughness": 1.0, "cameraparallax": True,
                    "cameraparallaxamount": 1.0, "cameraparallaxdelay": 0.0, "cameraparallaxmouseinfluence": 0.0},
        "camera": {"eye": "0 0 0", "center": "0 0 -1", "up": "0 1 0"},
        "objects": [
            {**solid, "id": 1, "name": "Middle", "color": "1 0 0", "origin": "640 360 0", "parallaxDepth": "0 0"},
            {**solid, "id": 2, "name": "Deep", "color": "0 1 0", "origin": "640 560 0", "parallaxDepth": "0.5 0"},
        ],
    })
    return {(568, 360): RED, (640, 360): GREY, (532, 160): GREEN, (568, 160): GREY}


def particles(folder):
    """Particles of 40 by 40 that don't move, except for the one with a trail"""
    def system(color="0 255 0", velocity="0 0 0", rate=0.0, burst=1, places=("0 0 0",), renderer="sprite",
               turned="0 0 0", **settings):
        return {
            "emitter": [{"id": 10 + i, "name": "sphererandom", "rate": rate, "instantaneous": burst, "distancemax": 0,
                         "distancemin": 0, "directions": "1 1 0", "origin": place} for i, place in enumerate(places)],
            "initializer": [{"id": 1, "name": "sizerandom", "min": 80, "max": 80},
                            {"id": 2, "name": "lifetimerandom", "min": 100, "max": 100},
                            {"id": 3, "name": "colorrandom", "min": color, "max": color},
                            {"id": 4, "name": "velocityrandom", "min": velocity, "max": velocity},
                            {"id": 7, "name": "rotationrandom", "min": turned, "max": turned}],
            "operator": [{"id": 5, "name": "movement", "gravity": "0 0 0", "drag": 0}],
            "renderer": [{"id": 6, "name": renderer, "length": 50.0}], "maxcount": 10, "material": "materials/dot.json",
            **settings}

    def child(name, kind, origin):
        return {"id": 20, "name": f"particles/{name}.json", "type": kind, "origin": origin, "maxcount": 5}

    systems = {
        # one every twenty seconds, so there's none yet without the time that has already passed
        "started": system(rate=0.05, burst=0, starttime=30),
        "colored": system(),
        "family": system("255 0 0", children=[child("beside", "static", "0 100 0"), child("above", "eventspawn", "100 0 0")]),
        "beside": system(),
        "above": system("0 0 255"),
        # turned clockwise, and the speed of the layer doesn't change that
        "turned": system(turned="0 0 0.4"),
        "fast": system(turned="0 0 0.7854"),
        "rope": system(places=("-50 0 0", "50 0 0"), renderer="rope"),
        "trail": system(velocity="100 0 0", renderer="ropetrail"),
    }
    layers = {"started": "200 600", "colored": "400 600", "family": "640 500", "rope": "300 300", "trail": "640 200",
              "turned": "900 500", "fast": "1100 500"}
    changes = {"colored": {"colorn": "0.7071 0 1"}, "fast": {"speed": 2.0}}
    save(folder, {
        "version": 1,
        "general": {**GENERAL, "orthogonalprojection": {"width": 1280, "height": 720}},
        "camera": {"eye": "0 0 0", "center": "0 0 -1", "up": "0 1 0"},
        "objects": [{"id": i + 1, "name": name, "particle": f"particles/{name}.json", "origin": f"{place} 0",
                     **({"instanceoverride": {"id": 30, **changes[name]}} if name in changes else {})}
                    for i, (name, place) in enumerate(layers.items())],
    }, [("materials/dot.json", {"passes": [{"shader": "genericparticle", "blending": "translucent", "cullmode": "nocull",
                                            "depthtest": "disabled", "depthwrite": "disabled", "textures": ["util/white"]}]}),
        *((f"particles/{name}.json", data) for name, data in systems.items())])
    return {(200, 120): GREEN, (400, 120): (128, 0, 255), (640, 220): RED, (640, 120): GREEN, (740, 220): BLUE,
            (300, 405): GREEN, (300, 435): GREEN, (300, 470): GREY, (690, 505): GREEN, (690, 535): GREEN, (590, 520): GREY,
            (923, 211): GREEN, (909, 197): GREY, (1100, 196): GREEN, (1117, 203): GREY}


def marker(size=64):
    """A texture that is white on its right side, for seeing how a particle is turned"""
    rows = [b"".join(bytes((255, 255, 255, 255)) if 34 <= x < 60 and 12 <= y < 52 else bytes(4)
                      for x in range(size)) for y in range(size)]
    return (b"TEXV0005\0TEXI0001\0" + struct.pack("<7i", 0, 0, size, size, size, size, 0) + b"TEXB0003\0"
            + struct.pack("<3i", 1, -1, 1) + struct.pack("<5i", size, size, 0, 0, size * size * 4) + b"".join(rows))


def chance(folder):
    """Sizes without one end use the measured defaults min 5 and max 50, and exponent 3 turns a marked sprite mostly
    towards the fixed direction"""
    def single(**settings):
        return {
            "emitter": [{"id": 10, "name": "sphererandom", "rate": 0, "instantaneous": 1, "distancemax": 0,
                         "distancemin": 0, "directions": "1 1 0", "origin": "0 0 0"}],
            "initializer": [{"id": 1, "name": "sizerandom", **settings},
                            {"id": 2, "name": "lifetimerandom", "min": 100, "max": 100},
                            {"id": 3, "name": "colorrandom", "min": "255 255 255", "max": "255 255 255"},
                            {"id": 4, "name": "velocityrandom", "min": "0 0 0", "max": "0 0 0"},
                            {"id": 5, "name": "rotationrandom", "min": "0 0 0", "max": "0 0 0"}],
            "operator": [{"id": 6, "name": "movement", "gravity": "0 0 0", "drag": 0}],
            "renderer": [{"id": 7, "name": "sprite"}], "maxcount": 1, "material": "materials/dot.json"}

    marked = {
        "emitter": [{"id": 10, "name": "sphererandom", "rate": 0, "instantaneous": 600, "distancemax": 0,
                     "distancemin": 0, "directions": "1 1 0", "origin": "0 0 0"}],
        "initializer": [{"id": 1, "name": "sizerandom", "min": 100, "max": 100},
                        {"id": 2, "name": "lifetimerandom", "min": 100, "max": 100},
                        {"id": 3, "name": "colorrandom", "min": "255 255 255", "max": "255 255 255"},
                        {"id": 4, "name": "velocityrandom", "min": "0 0 0", "max": "0 0 0"},
                        {"id": 5, "name": "alpharandom", "min": 0.02, "max": 0.02},
                        {"id": 6, "name": "rotationrandom", "min": "0 0 0", "max": "0 0 6.283185", "exponent": 3}],
        "operator": [{"id": 7, "name": "movement", "gravity": "0 0 0", "drag": 0}],
        "renderer": [{"id": 8, "name": "sprite"}], "maxcount": 600, "material": "materials/own/marked.json"}

    systems, objects, expected = {}, [], {}
    for i in range(6):
        for kind, size, scale, y in (("small", {"max": 5}, "4 4 4", 100), ("large", {"min": 50}, "1 1 1", 420)):
            name = f"{kind}{i}"
            systems[name] = single(**size)
            x = 140 + 100 * i
            objects.append({"id": 2 * i + (1 if kind == "small" else 2), "name": name,
                            "particle": f"particles/{name}.json", "origin": f"{x} {720 - y} 0", "scale": scale})
            expected[(x + (4 if kind == "small" else 11), y)] = (255, 255, 255)
    systems["marked"] = marked
    objects.append({"id": 20, "name": "marked", "particle": "particles/marked.json", "scale": "1 1 1",
                    "origin": "950 570 0"})
    # exponent 3 keeps the marked side near its fixed direction, where the corner stays bright, unlike an even turn
    expected[(970, 162)] = (229, 229, 229)
    save(folder, {
        "version": 1, "general": {**GENERAL, "orthogonalprojection": {"width": 1280, "height": 720}, "clearcolor": "0 0 0"},
        "camera": {"eye": "0 0 0", "center": "0 0 -1", "up": "0 1 0"}, "objects": objects,
    }, [("materials/dot.json", {"passes": [{"shader": "genericparticle", "blending": "translucent", "cullmode": "nocull",
                                            "depthtest": "disabled", "depthwrite": "disabled", "textures": ["util/white"]}]}),
        ("materials/own/marked.json", {"passes": [{"shader": "genericparticle", "blending": "translucent",
                                                   "cullmode": "nocull", "depthtest": "disabled", "depthwrite": "disabled",
                                                   "textures": ["own/marker"]}]}),
        ("materials/own/marker.tex", marker()),
        *((f"particles/{name}.json", data) for name, data in systems.items())])
    return expected


def scripted(folder):
    """The background says whether the scripts on the settings go first, and whether they can read and change settings"""
    clear = """
        shared.top = (shared.top || '') + 'S';
        let first;
        export function init(value) { shared.init = (shared.init || '') + 'S'; first = value.x; }
        export function update(value) {
            if (engine.runtime > 1) return;
            thisScene.bloomstrength = 0.75;
            const good = [shared.top === 'SL', shared.init === 'SL', first === 0.5, thisLayer === thisObject,
                          thisLayer.bloomstrength === 0.75, thisScene.bloomthreshold === 0.25,
                          thisScene.skylightcolor.x === 0.125, !thisScene.bloom];
            shared.failed = good.indexOf(false);
            return shared.failed < 0 ? new Vec3(0, 1, 0) : new Vec3(1, shared.failed / 10, 0);
        }"""
    layer = """
        shared.top = (shared.top || '') + 'L';
        export function init() { shared.init = (shared.init || '') + 'L'; }
        export function update(value) { return value; }"""
    save(folder, {
        "version": 1,
        "general": {**GENERAL, "orthogonalprojection": {"width": 1280, "height": 720}, "skylightcolor": "0.125 0 0",
                    "clearcolor": {"value": "0.5 0 0", "script": clear}, "bloomstrength": 0.4, "bloomthreshold": 0.25,
                    "zoom": {"value": 1.0, "script": "export function update() { return 2; }"}},
        "camera": {"eye": "0 0 0", "center": "0 0 -1", "up": "0 1 0"},
        "objects": [{"id": 1, "name": "Square", "image": "models/util/solidlayer.json", "size": "40 40", "color": "0 0 1",
                     "origin": {"value": "740 360 0", "script": layer}}],
    })
    return {(200, 200): GREEN, (840, 360): BLUE, (875, 360): BLUE, (890, 360): GREEN}


def glowing(folder):
    save(folder, {
        "version": 1,
        "general": {**GENERAL, "orthogonalprojection": {"width": 1280, "height": 720}, "clearcolor": "0 0 0",
                    "bloom": {"value": False, "script": "export function update() { return engine.runtime > 0.5; }"},
                    "bloomstrength": {"value": 0.0, "script": "export function update() { return 2; }"},
                    "bloomthreshold": 0.5},
        "camera": {"eye": "0 0 0", "center": "0 0 -1", "up": "0 1 0"},
        "objects": [{"id": 1, "name": "Square", "image": "models/util/solidlayer.json", "size": "120 120",
                     "color": "1 1 1", "origin": "400 360 0"}],
    })
    return {(400, 360): (255, 255, 255), (465, 360): (98, 98, 98), (480, 360): (36, 36, 36), (640, 360): (0, 0, 0)}


# what scripts have to find, as measured in the real program. "text" is a text layer with a script of its own
ANSWERS = [
    "shared.text === 'string Hello' && shared.others === 'Text'",
    "thisScene.getLayer('Text').text === '12.5'",
]
VECTORS = [
    "'' + new Vec3(1, 2, 3) === '1 2 3' && JSON.stringify(new Vec2(1, 2)) === '{\"x\":1,\"y\":2}'",
    "'' + new Vec3() === '0 0 0' && '' + new Vec3(2) === '2 2 2' && '' + new Vec3(1, 2) === '1 2 0'",
    "'' + new Vec3('1 2 3') === '1 2 3' && '' + new Vec3(new Vec2(4, 5)) === '4 5 0' && new Vec3('a').x !== 0",
    "'' + new Vec3(1, 2, 3).add(new Vec2(1, 1)) === '2 3 3' && '' + new Vec2(1, 2).multiply(2) === '2 4'",
    "'' + new Vec3(1, 2, 3).mix(new Vec3(3, 4, 5), new Vec3(0, 1, 0.5)) === '1 4 4'",
    "'' + new Vec3(5, -5, 7).mod(3) === '2 1 1' && '' + new Vec3(1.5, 2.5, -1.5).round() === '2 3 -1'",
    "'' + new Vec3(1, 2, 3).step(2) === '0 1 1' && new Vec3(1, 2, 3).smoothStep(0, 4).y === 0.5",
    "'' + new Vec3(1, 2, 3).clamp(1.5, 2.5) === '1.5 2 2.5' && '' + new Vec3(1, 2, 3).reflect(new Vec3(0, 1, 0)) === '1 -2 3'",
    "'' + new Vec3(1, 2, 3).project(new Vec3(0)) === '0 0 0' && Number.isNaN(new Vec3(0).normalize().x)",
    "'' + new Vec2(3, 4).perpendicular() === '4 -3' && Math.round(new Vec2(3, 4).angleBetween(new Vec2(1, 0))) === -53",
    "'' + new Vec2(3, 4).rotate(90).round() === '-4 3' && new Vec3(1, 2, 3).equals(new Vec3(1, 2, 3))",
    "'' + new Vec3(1, 2, 3).toSpherical().round() === '4 58 72' && Vec3.fromSpherical(1, 0, 0).y === 1",
    "(() => { const v = new Vec2(1, 2); v.z = 9; return v.z === 9 && 'x' in v && v instanceof Vec2; })()",
    "(() => { const kept = thisScene.getLayer('Text').origin; kept.x = 5; return thisScene.getLayer('Text').origin.x === 0; })()",
    # vectors of a layer can do the same as those a script makes
    "(() => { const v = thisScene.getLayer('Text').origin; return '' + v.add(1) === '1 1 1' && '' + v.mix(new Vec3(2), 0.5) "
    "=== '1 1 1' && v.length() === 0 && '' + v.copy().round() === '0 0 0' && v instanceof Vec3; })()",
]


# where layers are, what they give and what they take
LAYERS = [
    "thisScene.getLayer(0).name === 'Text' && thisScene.getLayer('No') === null && thisScene.getLayer(9999) === null",
    "thisScene.getLayerByID('1').name === 'Text' && thisScene.getLayerByID(1) === null",
    "thisScene.getLayerIndex('Text') === 0 && thisScene.getLayerIndex(thisScene.getLayer('Text')) === 0",
    "thisScene.getLayer('Plain') === thisScene.getLayer('Plain') && thisObject === thisLayer && 'origin' in thisLayer",
    "thisScene.getLayer('Plain').own === 'kept' && thisLayer.id === undefined && thisLayer.text === undefined",
    "thisScene.getLayer('Child').getParent() === thisScene.getLayer('Plain') && thisLayer.getParent() === null",
    "thisScene.getLayer('Plain').getChildren()[0].name === 'Child' && thisLayer.getChildren().length === 0",
    # degrees for scripts, radians in the file
    "Math.abs(thisScene.getLayer('Turned').angles.z - 90) < 0.01",
    "Math.abs(thisScene.getLayer('Turned').getTransformMatrix().m[1] - 2) < 0.01",
    # the middle of a layer that is aligned to its left side
    "Math.abs(thisScene.getLayer('Left').getTransformMatrix().m[12] - 150) < 0.01",
    "(() => { const l = thisScene.getLayer('Plain'); l.alpha = '0.5'; l.visible = 1; l.origin = new Vec2(1, 2); "
    "l.scale = null; return l.alpha === 1 && l.visible === false && '' + l.origin === '100 50 0' && l.scale.x === 1; })()",
    "(() => { const l = thisScene.getLayer('Child'); l.alpha = 0.25; l.visible = false; l.origin = {x: 1, y: 2, z: 3}; "
    "l.scale = 2; return l.alpha === 0.25 && '' + l.origin === '1 2 3' && '' + l.scale === '2 2 2'; })()",
    "'' + thisLayer.size === '20 20' && thisLayer.alignment === 'center' && thisLayer.solid && !thisLayer.perspective",
    "'' + thisScene.getLayer('Text').padding === '8 8' && thisScene.getLayer('Text').alignment === undefined",
    "thisLayer.getEffect(0) === null && thisLayer.getAnimation() === null && thisLayer.getVideoTexture() === null",
    "thisLayer.getTextureAnimation() === null && thisLayer.getAnimationLayer(0) === null && !thisLayer.play",
    "thisScene.getInitialLayerConfig('Plain').origin === '100 50 0' && thisScene.getInitialLayerConfig('No') === null",
    # what the script of the layer "Maker" notes
    "shared.made === 'new 5 6 7|1 1||third 2 2 2|text|empty'",
    "shared.gone === 'true null false'",
    "shared.sorted === 'true 0'",
]
ENGINE = [
    # all scripts run once, then all init (), and so on
    "shared.order.startsWith('Child alpha:t Child origin:t Plain scale:t Child alpha:i Child origin:i Plain scale:i "
    "Child alpha:p Child origin:p Plain scale:p Child alpha:u Child origin:u Plain scale:u')",
    "shared.status === true && shared.playing === undefined",
    "shared.timer === 'Maker/Maker'",
    "typeof setTimeout === 'undefined' && typeof WEMath === 'undefined' && typeof engine.setTimeout(() => {}, 1) === 'function'",
    "engine.isDesktopDevice() && !engine.isMobileDevice() && engine.isLandscape() && typeof engine.userProperties === 'object'",
    "(() => { const old = console.log; console.log = () => 5; const good = console.log() === 5; console.log = old; return good; })()",
]
TIMELINES = [
    # stays at its first frame until a script starts it, but shows that frame and not its value
    "(() => { const l = thisScene.getLayer('Paused'), a = l.getAnimation('fade'); return !a.isPlaying() && a.getFrame() === 0 "
    "&& Math.abs(l.alpha - 0.2) < 0.001 && a.name === 'fade' && a.frameCount === 60 && a.duration === 2 && a.fps === 30; })()",
    # over, and what a script wrote is gone in the next frame
    "(() => { const l = thisScene.getLayer('Over'), a = l.getAnimation('short'); const good = !a.isPlaying() "
    "&& a.getFrame() === 15 && Math.abs(l.alpha - 0.5) < 0.001; l.alpha = 0.9; return good && l.alpha > 0.8; })()",
    # from the last key back to the first one
    "(() => { const l = thisScene.getLayer('Wrapped'), f = l.getAnimation('w').getFrame(); "
    "return Math.abs(l.alpha - (f < 30 ? 0.2 + 0.02 * f : 0.8 - 0.02 * (f - 30))) < 0.001 && f <= 60; })()",
    "(() => { const l = thisScene.getLayer('Mirrored'), f = l.getAnimation('m').getFrame(); "
    "return Math.abs(l.alpha - Math.min(0.8, 0.2 + 0.02 * f)) < 0.001 && f <= 60; })()",
    # its script finds it without a name, and gets the value of the timeline every time
    "shared.half === 'half 0.1'",
    "shared.stopped === 'false 0 true 45 45'",
    "thisScene.getAnimation('fade') !== null && thisScene.getAnimation('No') === null",
]
CURSOR = [
    # 320, 360 is where the mouse is. Hidden layers and those below others get it as well
    "shared.under === '40 20'",
    "shared.rotated === '25 5'",
    "shared.beside === undefined && shared.hollow === undefined",
    "shared.moved === 'left'",
]
PARTICLES = [
    "(() => { const p = thisScene.getLayer('Dots'); return p.instance.rate === 1 && '' + p.instance.colorn === '1 1 1' "
    "&& '' + p.instance.controlpoint0 === '0 0 0' && p.alpha === undefined && p.size === undefined; })()",
    "shared.particles === 'true true false'",
]

def started(folder):
    """Dots that are there from the start keep their size, those that come later get the one a script gives them"""
    script = "export function update() { return 0.1; }"
    save(folder, {
        "version": 1,
        "general": {**GENERAL, "orthogonalprojection": {"width": 1280, "height": 720}, "clearcolor": "0 0 0"},
        "camera": {"eye": "0 0 0", "center": "0 0 -1", "up": "0 1 0"},
        "objects": [{"id": index, "name": name, "particle": f"particles/{name}.json", "origin": f"{300 * index} 360 0",
                     "instanceoverride": {"id": 1, "size": {"value": 1.0, "script": script}}}
                    for index, name in enumerate(("early", "late"), 1)],
    }, [*((f"particles/{name}.json", {
        "emitter": [{"id": 10, "name": "sphererandom", "rate": 20, "distancemax": 0, "distancemin": 0, "origin": "0 0 0"}],
        "initializer": [{"id": 2, "name": "lifetimerandom", "min": 100, "max": 100}, {"id": 3, "name": "sizerandom", "min": 80, "max": 80},
                        {"id": 4, "name": "colorrandom", "min": "0 255 0", "max": "0 255 0"}], "operator": [],
        "renderer": [{"id": 6, "name": "sprite"}], "maxcount": 100, "starttime": time, "material": "materials/dot.json"})
        for name, time in (("early", 1), ("late", 0))),
        ("materials/dot.json", {"passes": [{"shader": "genericparticle", "blending": "translucent", "cullmode": "nocull",
                                            "depthtest": "disabled", "depthwrite": "disabled", "textures": ["util/white"]}]})])
    return {(300, 360): GREEN, (315, 360): GREEN, (600, 360): GREEN, (615, 360): (0, 0, 0)}


OPTIONS = [
    # what the script "Options" notes: calculating with anything, like in every script, and options it can write to
    "shared.mixed === '2|1 2 3NaN|11|0.15625'",
    "shared.options === '3 true 5 6 s,q'",
    "(() => { const old = console.error; console.error = () => 5; const good = console.error() === 5; console.error = old; "
    "return good; })()",
]
PARENTS = [
    "shared.parents === '-700 200 0/100 0 0/0.5 0.5 1/Invalid parent configuration./par/null'",
]
PUPPETS = [
    # scripts on an animation of a puppet have that as their object
    "shared.puppet === 'function false true one 10 10 1'",
    "shared.ended === 1",
    "(() => { const l = thisScene.getLayer('Bent'); return l.getBoneCount() === 2 && l.getBoneIndex('arm') === 1 "
    "&& l.getBoneIndex('no') === -1 && l.getBoneIndex(1) === -1 && l.getBoneParentIndex('arm') === 0; })()",
    # turned by 28.6 degrees around a place 10 pixels to the right, on a layer that is twice as big
    "(() => { const m = thisScene.getLayer('Bent').getBoneTransform('arm').m; return Math.abs(m[0] - 2 * Math.cos(0.5)) < 0.001 "
    "&& Math.abs(m[12] + 880) < 0.01 && Math.abs(m[13] - 300) < 0.01; })()",
    "'' + thisScene.getLayer('Bent').getLocalBoneOrigin(1) === '10 0 0' && thisLayer.getBoneCount() === 0",
    "(() => { const l = thisScene.getLayer('Bent'), o = l.getAttachmentOrigin('hand'); return l.getAttachmentIndex('hand') === 0 "
    "&& l.getAttachmentIndex('no') === -1 && Math.abs(o.x + 871.22) < 0.01 && Math.abs(o.y - 304.79) < 0.01 "
    "&& Math.abs(l.getAttachmentAngles(0).z - 28.648) < 0.01 && '' + l.getAttachmentOrigin('no') === '-900 300 0'; })()",
    # goes right to the point it is attached to
    "(() => { const k = thisScene.getLayer('Held'); k.setParent('Bent', 'hand', true); const o = k.getTransformMatrix().translation(); "
    "return '' + k.origin + k.scale === '0 0 01 1 1' && Math.abs(o.x + 871.22) < 0.01; })()",
]


def puppet(events=(), mirrored=False):
    """A square on two bones. The second one is 10 pixels to the right and turns by a radian in a second"""
    side = -1 if mirrored else 1

    def floats(*values):
        return struct.pack(f"<{len(values)}f", *values)

    def ints(*values):
        return struct.pack(f"<{len(values)}i", *values)

    def text(value):
        return value.encode() + b"\0"

    def moved(x):
        return floats(1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, 0, 0, 1)

    def animation(identifier, mode):
        data = ints(identifier, 0) + text("Turn") + text(mode) + floats(10) + ints(10, 0, 2)
        for bone in (0, 1):
            data += ints(0, 11 * 36)
            data += b"".join(floats(10 * bone, 0, 0, 0, 0, bone * frame / 10, 1, 1, 1) for frame in range(11))
        data += bytes(32) + ints(len(events))
        return data + b"".join(floats(frame / 10) + text(json.dumps({"frame": frame, "name": name})) for name, frame in events)

    corners = [(-50, -50, 0), (50, -50, 0), (50, 50, 1), (-50, 50, 1)]
    vertices = b"".join(floats(x, y, 0, 0, 0, 1, 1, 0, 0, 1) + ints(bone, 0, 0, 0)
                        + floats(1, 0, 0, 0, (side * x + 50) / 100, (50 - y) / 100) for x, y, bone in corners)
    data = text("MDLV0023") + ints(0x1800009, 1, 1) + text("materials/bent.json") + bytes(28)
    data += ints(0x180000f, len(vertices)) + vertices + ints(12) + struct.pack("<6H", 0, 1, 2, 0, 2, 3)
    data += b"\0\1" + ints(16, 0, 0, 0, 6, 0)
    for name, content in (
        ("MDLS0004", ints(2) + text("root") + ints(1, -1, 64) + moved(0) + text("") + text("arm") + ints(1, 0, 64) + moved(10)
         + text("")),
        ("MDAT0001", struct.pack("<2H", 1, 1) + text("hand") + moved(5)),
        ("MDLA0006", ints(2) + animation(1, "loop") + animation(2, "single")),
    ):
        data += text(name)
        # where the next one starts
        data += ints(len(data) + 4 + len(content)) + content
    return data


def answering(folder):
    """One small square for every answer, green if it is right"""
    script = "export function update() {{ let good; try {{ good = {}; }} catch (e) {{ console.log(e); }} return good === true " \
             "? new Vec3(0, 1, 0) : new Vec3(1, 0, 0); }}"
    text = "export function init(value) { shared.text = typeof value + ' ' + value; }\n" \
           "export function update() { shared.others = thisScene.getLayer('Text').name; return 12.5; }"
    note = "const note = part => { shared.order = (shared.order ? shared.order + ' ' : '') + thisLayer.name + ' NAME:' + part; };\n" \
           "let once; note('t'); export function init() { note('i'); } export function applyUserProperties() { note('p'); }\n" \
           "export function update() { if (!once) note('u'); once = true; }"
    maker = """
const asset = engine.registerAsset('models/util/solidlayer.json');
export function init() {
    thisScene.getLayer('Plain').own = 'kept';
    const made = thisScene.createLayer({image: asset, name: 'new', origin: new Vec3(5, 6, 7), size: '4 4', visible: false});
    const plain = thisScene.createLayer(asset);
    const third = thisScene.createLayer({image: asset, name: 'third', scale: new Vec3(2, 2, 2), visible: false});
    const text = thisScene.createLayer({text: 'text', font: 'systemfont_arial', visible: false});
    shared.made = [made.name + ' ' + made.origin, plain.size, plain.name, third.name + ' ' + third.scale, text.text,
                   thisScene.createLayer({name: 'empty'}).name].join('|');
    shared.gone = [thisScene.destroyLayer('new'), thisScene.getLayer('new'), thisScene.destroyLayer('No')].join(' ').replace('  ', ' null ');
    shared.sorted = thisScene.sortLayer(third, 0) + ' ' + thisScene.getLayerIndex(third);
    thisScene.destroyLayer(third);
    thisScene.destroyLayer(plain);
    engine.setTimeout(() => { shared.timer = thisLayer.name + '/' + thisObject.name; }, 100);
}
export function mediaStatusChanged(event) { shared.status = event.enabled; }
export function mediaPlaybackChanged(event) { shared.playing = event.state; }"""
    half = "let time = 0; export function update(value) { time += engine.frametime; if (time > 0.6 && !shared.half) shared.half = " \
           "thisObject.getAnimation().name + ' ' + (value / 5).toFixed(1); return value / 5; }"
    stopper = """
export function init() {
    const a = thisObject.getAnimation(), notes = [];
    a.stop(); notes.push(a.isPlaying(), a.getFrame());
    a.play(); notes.push(a.isPlaying());
    a.pause(); a.setFrame(45); notes.push(a.getFrame());
    engine.setTimeout(() => { shared.stopped = [...notes, a.getFrame()].join(' '); }, 300);
}"""
    mouse = "const note = event => { shared.NAME = Math.round(event.localPosition.x) + ' ' + Math.round(event.localPosition.y); };\n" \
            "export function cursorEnter(event) { note(event); }\n" \
            "export function cursorMove(event) { note(event); }\n" \
            "export function cursorLeave() { shared.NAME = 'left'; }"
    options = """import * as WEMath from 'WEMath';
export var scriptProperties = createScriptProperties().addSlider({name: 's', label: 's', value: 3, min: 0, max: 9}).finish();
export function init() {
    shared.mixed = [WEMath.mix(1, 3, 0.5), WEMath.mix(new Vec3(1, 2, 3), 5, 0.5), WEMath.mix('1', '3', 0.5),
                    WEMath.smoothStep('0', '4', '1')].join('|');
    const notes = [scriptProperties.s, scriptProperties.hasOwnProperty('s')];
    scriptProperties.s = 5;
    scriptProperties.q = 6;
    shared.options = [...notes, scriptProperties.s, scriptProperties.q, Object.keys(scriptProperties)].join(' ');
}"""
    parents = """
export function init() {
    const kid = thisScene.getLayer('kid'), par = thisScene.getLayer('par'), notes = [];
    kid.setParent(par); notes.push(kid.origin);
    kid.setParent(null); kid.setParent('par', true); notes.push(kid.origin, kid.scale);
    try { par.setParent(kid); } catch (error) { notes.push(error.message); }
    notes.push(kid.getParent().name);
    kid.setParent(undefined); notes.push(kid.getParent());
    shared.parents = notes.map(String).join('/');
}"""
    bent = """
export function init(value) {
    shared.puppet = [typeof thisObject.addEndedCallback, thisObject === thisLayer, thisObject === thisLayer.getAnimationLayer(0),
                     thisObject.name, thisObject.frameCount, thisObject.fps, thisObject.duration].join(' ');
    thisObject.addEndedCallback(() => { shared.ended = (shared.ended || 0) + 1; });
    return value;
}"""
    still = "export function init(value) { thisObject.pause(); thisObject.setFrame(5); return value; }"
    # two seconds are over when the picture is taken
    dots = "let time = 0, step = 0; const notes = [];\n" \
           "export function update() { time += engine.frametime; const all = [() => { thisLayer.pause(); }, " \
           "() => { thisLayer.emitParticles(3); }, () => { notes.push(thisLayer.isPlaying()); thisLayer.play(); }, " \
           "() => { notes.push(thisLayer.isPlaying()); thisLayer.stop(); }, () => { notes.push(thisLayer.isPlaying()); " \
           "shared.particles = notes.join(' '); }]; if (time > 0.1 * step && step < 5) all[step++](); }"

    def timeline(mode, name, length=60, **options):
        key = {"back": {"enabled": False}, "front": {"enabled": False}}
        return {"value": 1.0, "animation": {
            "c0": [{"frame": 0, "value": 0.2, **key}, {"frame": 30, "value": 0.8, **key}],
            "options": {"fps": 30, "length": length, "mode": mode, "name": name, **options}}}

    def solid(identifier, name, origin="-500 0 0", size="20 20", **settings):
        return {"id": identifier, "name": name, "image": "models/util/solidlayer.json", "size": size, "origin": origin,
                "visible": False, **settings}

    def listening(name, origin, **settings):
        return {"origin": {"value": origin, "script": mouse.replace("NAME", name)}, **settings}

    def bending(identifier, name, animation, script):
        return {"id": identifier, "name": name, "image": "models/bent.json", "origin": "-900 300 0", "scale": "2 2 1",
                "size": "100 100", "animationlayers": [{"id": 1, "animation": animation, "name": "one", "additive": False,
                                                        "blend": 1.0, "rate": 1.0, "visible": {"value": True, "script": script}}]}

    objects = [
        {"id": 1, "name": "Text", "text": {"value": "Hello", "script": text}, "font": "systemfont_arial",
         "pointsize": 20.0, "origin": "0 0 0", "size": "300 80", "color": "0 0 0", "visible": False},
        # a child that comes before its parent keeps its place
        solid(3, "Child", {"value": "0 0 0", "script": note.replace("NAME", "origin")}, parent=2,
              alpha={"value": 1.0, "script": note.replace("NAME", "alpha")}),
        solid(2, "Plain", "100 50 0", scale={"value": "1 1 1", "script": note.replace("NAME", "scale")}),
        solid(4, "Turned", angles="0 0 1.5707963", scale="2 2 1"),
        solid(5, "Left", "100 0 0", "100 20", alignment="left"),
        solid(6, "Maker", {"value": "0 0 0", "script": maker}),
        solid(10, "Paused", alpha=timeline("single", "fade", startpaused=True)),
        solid(11, "Over", alpha=timeline("single", "short", 15)),
        solid(12, "Wrapped", alpha=timeline("loop", "w", wraploop=True)),
        solid(13, "Mirrored", alpha=timeline("mirror", "m")),
        solid(14, "Half", alpha={**timeline("single", "half", startpaused=False, length=15), "script": half}),
        solid(15, "Stopper", alpha={**timeline("single", "stopper"), "script": stopper}),
        solid(20, "Under", size="100 60", **listening("under", "330 350 0")),
        solid(21, "Rotated", size="40 20", angles="0 0 1.5707963", scale="2 2 1", **listening("rotated", "330 350 0")),
        solid(22, "Beside", size="10 10", **listening("beside", "330 350 0")),
        solid(23, "Hollow", size="100 60", solid=False, **listening("hollow", "330 350 0")),
        # this one goes away from the mouse
        solid(24, "Moved", origin={"value": "320 360 0", "script": mouse.replace("NAME", "moved") + "\n"
              "export function update(value) { return shared.moved ? new Vec3(900, 0, 0) : value; }"}),
        {"id": 30, "name": "Dots", "particle": "particles/dots.json",
         "origin": {"value": "-500 0 0", "script": dots}},
        solid(40, "Options", {"value": "0 0 0", "script": options}),
        solid(41, "par", "-900 200 0", scale="2 2 1"),
        solid(42, "kid", "-700 200 0"),
        solid(43, "Parents", {"value": "0 0 0", "script": parents}),
        bending(44, "Once", 2, bent),
        bending(45, "Bent", 1, still),
        solid(46, "Held", "-700 200 0"),
    ]
    expected = {}
    for index, answer in enumerate(ANSWERS + VECTORS + LAYERS + ENGINE + TIMELINES + CURSOR + PARTICLES + OPTIONS + PARENTS
                                       + PUPPETS):
        x, y = 30 + index % 40 * 30, 30 + index // 40 * 30
        objects.append({"id": 100 + index, "name": f"Answer {index}", "image": "models/util/solidlayer.json",
                        "size": "20 20", "origin": f"{x} {720 - y} 0",
                        "color": {"value": "0 0 1", "script": script.format(answer)}})
        expected[x, y] = GREEN
    save(folder, {
        "version": 1,
        "general": {**GENERAL, "orthogonalprojection": {"width": 1280, "height": 720}, "clearcolor": "0 0 0"},
        "camera": {"eye": "0 0 0", "center": "0 0 -1", "up": "0 1 0"},
        "objects": objects,
    }, [("particles/dots.json", {
        "emitter": [{"id": 10, "name": "sphererandom", "rate": 20, "distancemax": 0, "distancemin": 0, "origin": "0 0 0"}],
        "initializer": [{"id": 2, "name": "lifetimerandom", "min": 100, "max": 100}], "operator": [],
        "renderer": [{"id": 6, "name": "sprite"}], "maxcount": 100, "material": "materials/dot.json"}),
        ("materials/dot.json", {"passes": [{"shader": "genericparticle", "blending": "translucent", "cullmode": "nocull",
                                            "depthtest": "disabled", "depthwrite": "disabled", "textures": ["util/white"]}]}),
        *bent_files()])
    return expected


def bent_files(events=(), mirrored=False):
    return [("models/bent.json", {"width": 100, "height": 100, "material": "materials/bent.json", "puppet": "models/bent_puppet.mdl",
                                  "cropoffset": "20 -10"}),
            ("models/bent_puppet.mdl", puppet(events, mirrored)),
            ("materials/bent.json", {"passes": [{"shader": "genericimage4", "blending": "translucent", "cullmode": "nocull", "combos": {},
                                                 "depthtest": "disabled", "depthwrite": "disabled", "textures": ["util/white"]}]})]


def effect(name, shader, vertex=None):
    """An effect with one pass"""
    return [(f"effects/{name}/effect.json", {"name": name, "version": 1, "passes": [{"material": f"materials/effects/{name}.json"}]}),
            (f"materials/effects/{name}.json", {"passes": [{"shader": f"effects/{name}", "blending": "normal", "cullmode": "nocull",
                                                            "depthtest": "disabled", "depthwrite": "disabled"}]}),
            (f"shaders/effects/{name}.vert", vertex or VERTEX), (f"shaders/effects/{name}.frag", shader)]


# its setting has the same name as the opacity of the layer
FADE = b"""
varying vec2 v_TexCoord;
uniform sampler2D g_Texture0; // {"hidden":true}
uniform float g_UserAlpha; // {"material":"alpha","default":1.0}
void main() {
    vec4 color = texSample2D(g_Texture0, v_TexCoord);
    color.a *= g_UserAlpha;
    gl_FragColor = color;
}
"""


def faded(alpha, identifier=100):
    return [{"id": identifier, "name": "Fade", "file": "effects/fade/effect.json",
             "passes": [{"id": identifier + 1, "constantshadervalues": {"alpha": alpha}}]}]


def layered(folder):
    """Color and opacity of the layer count once, and settings of effects are not mixed up with them"""
    solid = {"image": "models/util/solidlayer.json", "size": "100 100", "parallaxDepth": "0 0"}
    save(folder, {
        "version": 1, "general": {**GENERAL, "orthogonalprojection": {"width": 1280, "height": 720}},
        "camera": {"eye": "0 0 0", "center": "0 0 -1", "up": "0 1 0"},
        "objects": [
            {**solid, "id": 1, "name": "Effect", "color": "1 0 0", "origin": "200 360 0", "effects": faded(0.5)},
            {**solid, "id": 2, "name": "Layer", "color": "1 0 0", "alpha": 0.5, "origin": "400 360 0", "effects": faded(1.0)},
            {**solid, "id": 3, "name": "Both", "color": "1 0 0", "alpha": 0.5, "origin": "600 360 0", "effects": faded(0.5)},
            {**solid, "id": 4, "name": "Added", "color": "0 0 1", "alpha": 0.5, "origin": "800 360 0", "colorBlendMode": 31},
        ],
    }, effect("fade", FADE))
    return {(200, 360): (153, 26, 26), (400, 360): (153, 26, 26), (600, 360): (102, 38, 38), (800, 360): (51, 51, 179)}


MARK = b"""
varying vec2 v_TexCoord;
uniform sampler2D g_Texture0; // {"hidden":true}
uniform vec3 u_mark; // {"material":"mark","default":"0 0 0"}
void main() {
    gl_FragColor = texSample2D(g_Texture0, v_TexCoord) + vec4(u_mark, 0.0);
}
"""
OTHER = b"""
varying vec2 v_TexCoord;
uniform sampler2D g_Texture1; // {"hidden":true}
void main() { gl_FragColor = texSample2D(g_Texture1, v_TexCoord); }
"""
PLAIN = b"""
varying vec2 v_TexCoord;
uniform sampler2D g_Texture0; // {"hidden":true}
void main() { gl_FragColor = texSample2D(g_Texture0, v_TexCoord); }
"""
# HLSL takes all of this: a varying with another size than in the vertex shader, that is changed, vectors that are cut,
# whole numbers times others, a number as condition, a name that means something in GLSL and text after a directive
LENIENT = b"""
varying vec4 v_TexCoord;
uniform sampler2D g_Texture0; // {"hidden":true}
uniform float u_half; // {"material":"half","default":0.5}
float third(float value) { return value; }
#if NOTHING == 1;
broken
#endif NOTHING
void main() {
    v_TexCoord.x *= 0.5;
    vec4 input = texSample2D(g_Texture0, v_TexCoord);
    int one = 1;
    vec3 color = input;
    color.b = one * 0.5;
    if (u_half) color.r = third(vec3(0.2, 1.0, 1.0));
    gl_FragColor = vec4(color, 1.0);
}
"""


def switched(folder):
    """Effects that are shown and hidden, pictures of other layers, and shaders that are only valid in HLSL"""
    solid = {"image": "models/util/solidlayer.json", "size": "100 100", "parallaxDepth": "0 0", "color": "0 0.4 0"}

    def mark(identifier, color, visible=True):
        return {"id": identifier, "name": f"Mark {identifier}", "file": "effects/mark/effect.json", "visible": visible,
                "passes": [{"id": identifier + 1, "constantshadervalues": {"mark": color}}]}

    def script(result, value=True):
        return {"value": value, "script": "let frame = 0; export function update() { frame++; return " + result + "; }"}

    def simple(identifier, name, **settings):
        return {"id": identifier, "name": name, "file": f"effects/{name}/effect.json", "passes": [{"id": identifier + 1, **settings}]}

    red, blue = "1 0 0", "0 0 1"
    layers = [
        {"effects": [mark(100, red, script("false")), mark(102, blue)]},
        {"effects": [mark(110, red), mark(112, blue, script("false"))]},
        {"effects": [mark(120, red, script("frame > 5", False)), mark(122, blue, script("frame < 5"))]},
        {"effects": [mark(130, red, script("false")), mark(132, blue, script("false"))]},
        # shown by the script of another layer
        {"name": "Shown", "effects": [mark(140, red, False), mark(142, blue, False)]},
        {"effects": [], "alpha": {"value": 1.0, "script": "export function update(value) { "
                     "thisScene.getLayer('Shown').getEffect(0).visible = true; return value; }"}},
        # has the picture of the compose layer, that is what's behind that one
        {"dependencies": [50], "effects": [simple(160, "other", textures=[None, "_rt_imageLayerComposite_50_a"])]},
        {"effects": [simple(170, "lenient")]},
        {"effects": [simple(180, "missing"), mark(182, blue)]},
        # its own picture instead of the white one of the material
        {"image": "models/instance.json", "color": "1 1 1", "instance": {"id": 5, "textures": ["util/black"]}},
    ]
    save(folder, {
        "version": 1, "general": {**GENERAL, "orthogonalprojection": {"width": 1280, "height": 720}},
        "camera": {"eye": "0 0 0", "center": "0 0 -1", "up": "0 1 0"},
        "objects": [
            {**solid, "id": 1, "name": "Behind", "color": "1 0 1", "origin": "1100 360 0"},
            {"id": 50, "name": "Compose", "image": "models/util/composelayer.json", "size": "100 100", "origin": "1100 360 0",
             "parallaxDepth": "0 0"},
            # covered by the layer whose picture it has
            {**solid, "id": 60, "name": "Below", "origin": "1100 120 0", "dependencies": [61]},
            {**solid, "id": 61, "name": "Above", "color": "0 0 1", "origin": "1100 120 0"},
            *({**solid, "id": 10 + i, "name": f"Layer {i}", "origin": f"{100 + 120 * (i % 8)} {600 - 240 * (i // 8)} 0", **layer}
              for i, layer in enumerate(layers)),
        ],
    }, [*effect("mark", MARK), *effect("other", OTHER), *effect("lenient", LENIENT),
        ("models/instance.json", {"instanced": True, "material": "materials/instance.json", "solidlayer": True}),
        ("materials/instance.json", {"passes": [{"shader": "effects/plain", "textures": ["util/white"], "blending": "normal",
                                                 "cullmode": "nocull", "depthtest": "disabled", "depthwrite": "disabled"}]}),
        ("shaders/effects/plain.vert", VERTEX), ("shaders/effects/plain.frag", PLAIN)])
    colors = [(0, 102, 255), (255, 102, 0), (255, 102, 0), (0, 102, 0), (255, 102, 0), (0, 102, 0), (255, 0, 255), (51, 102, 128),
              (0, 102, 255), (0, 0, 0)]
    return {(100 + 120 * (i % 8), 120 + 240 * (i // 8)): color for i, color in enumerate(colors)} | {(1100, 360): (255, 0, 255),
                                                                                                     (1100, 600): BLUE}


TOLD = (b"""
attribute vec3 a_Position;
attribute vec2 a_TexCoord;
uniform mat4 g_ModelViewProjectionMatrix;
uniform float u_value; // {"material":"one"}
uniform float u_shared; // {"material":"shared","default":0.1}
varying vec4 v_TexCoord;
void main() {
    gl_Position = mul(vec4(a_Position, 1.0), g_ModelViewProjectionMatrix);
    v_TexCoord = vec4(a_TexCoord, u_value, u_shared);
}
""", b"""
varying vec4 v_TexCoord;
uniform float u_value;	//{"material":"two","default":"0.75"}
uniform float u_other; // {"material":"shared","default":0.5}
void main() { gl_FragColor = vec4(v_TexCoord.z, u_value, v_TexCoord.w, 1.0); }
""")
PLACED = (b"""
attribute vec3 a_Position;
attribute vec2 a_TexCoord;
uniform mat4 g_ModelViewProjectionMatrix;
uniform mat4 g_LayerModelMatrix;
varying vec4 v_TexCoord;
void main() {
    vec3 position = a_Position;
    position.xy += vec2(200.0, 100.0);
    gl_Position = mul(vec4(position, 1.0), g_ModelViewProjectionMatrix);
    v_TexCoord = vec4(a_TexCoord, mul(vec4(0.0, 0.0, 0.0, 1.0), g_LayerModelMatrix).xy / vec2(1280.0, 720.0));
}
""", b"""
varying vec4 v_TexCoord;
void main() { gl_FragColor = vec4(v_TexCoord.zw, 0.0, 1.0); }
""")


def sheet(colors, size=32, width=256, seconds=0.25):
    """A texture with one picture for each color, and white where there are none"""
    row = b"".join(bytes([*color, 255]) * size for color in colors).ljust(width * 4, b"\xff")
    return (b"TEXV0005\0TEXI0001\0" + struct.pack("<7i", 0, 6, width, size, size * len(colors), size, 0)
            + b"TEXB0003\0" + struct.pack("<8i", 1, -1, 1, width, size, 0, 0, len(row) * size) + row * size
            + b"TEXS0003\0" + struct.pack("<3i", len(colors), size, size)
            + b"".join(struct.pack("<i7f", 0, seconds, i * size, 0, size, 0, 0, size) for i in range(len(colors))))


def placed(folder):
    """What shaders are told: settings of each stage, the corners and the place of a layer. And pictures of particles"""
    def layer(identifier, name, origin, **settings):
        return {"id": identifier, "name": name, "image": "models/util/solidlayer.json", "size": "100 100", "origin": origin,
                "parallaxDepth": "0 0", "color": "1 1 1",
                "effects": [{"id": identifier + 1, "name": name, "file": f"effects/{name}/effect.json",
                             "passes": [{"id": identifier + 2}]}], **settings}

    def system(**settings):
        return {"emitter": [{"id": 1, "name": "sphererandom", "rate": 0, "instantaneous": 1, "distancemax": 0, "distancemin": 0,
                             "directions": "1 1 0", "origin": "0 0 0"}],
                "initializer": [{"id": 2, "name": "sizerandom", "min": 80, "max": 80},
                                {"id": 3, "name": "lifetimerandom", "min": 100, "max": 100}],
                "operator": [], "renderer": [{"id": 4, "name": "sprite"}], "maxcount": 1, "starttime": 60,
                "material": "materials/sheet.json", **settings}

    systems = {"spread": system(animationmode="sequence"), "still": system(animationmode="sequence", sequencemultiplier=0),
               "once": system(animationmode="once", sequencemultiplier=0.5)}
    save(folder, {
        "version": 1, "general": {**GENERAL, "orthogonalprojection": {"width": 1280, "height": 720}},
        "camera": {"eye": "0 0 0", "center": "0 0 -1", "up": "0 1 0"},
        "objects": [layer(10, "told", "200 360 0"), layer(20, "placed", "640 360 0", scale="0.5 1 1"),
                    *({"id": 30 + i, "name": name, "particle": f"particles/{name}.json", "origin": f"{200 + 200 * i} 100 0"}
                      for i, name in enumerate(systems))],
    }, [*(file for name, (vertex, fragment) in (("told", TOLD), ("placed", PLACED)) for file in effect(name, fragment, vertex)),
        ("materials/own.tex", sheet((RED, GREEN, GREEN, BLUE, BLUE))),
        ("materials/sheet.json", {"passes": [{"shader": "genericparticle", "blending": "translucent", "cullmode": "nocull",
                                              "depthtest": "disabled", "depthwrite": "disabled", "textures": ["own"]}]}),
        *((f"particles/{name}.json", data) for name, data in systems.items())])
    return {(200, 360): (0, 191, 128), (640, 360): GREY, (740, 260): (128, 128, 0), (740, 360): GREY,
            (200, 620): BLUE, (400, 620): RED, (600, 620): GREEN}


COUNTER = b"""
varying vec2 v_TexCoord;
uniform sampler2D g_Texture0; // {"hidden":true}
void main() { gl_FragColor = texSample2D(g_Texture0, v_TexCoord) + vec4(0.1, -0.1, 0.0, 0.0); }
"""
BUFFER = b"""
varying vec2 v_TexCoord;
uniform sampler2D g_Texture0; // {"hidden":true}
uniform vec4 g_Texture0Resolution;
void main() { gl_FragColor = vec4(step(1.5, texSample2D(g_Texture0, v_TexCoord).SHOWN), g_Texture0Resolution.xy / 256.0, 1.0); }
"""


def buffered(folder):
    """Effects that count in framebuffers of their own, which are exchanged after every frame"""
    def counting(name, shown, swapped=True, **settings):
        buffers = [{"name": f"_rt_{name}{i}", "format": "rg1616f", "unique": True, **settings} for i in (1, 2)]
        first, second = (buffer["name"] for buffer in buffers)
        swap = [{"command": "swap", "source": first, "target": second}] if swapped else []
        return [(f"effects/{name}/effect.json", {"name": name, "version": 1, "fbos": buffers, "passes": [
                    {"material": "materials/effects/counter.json", "target": second, "bind": [{"name": first, "index": 0}]},
                    {"material": f"materials/effects/{name}.json", "bind": [{"name": second, "index": 0}]}, *swap]}),
                *effect(name, BUFFER.replace(b"SHOWN", shown))[1:]]

    kinds = {"plain": (b"r", {}), "negative": (b"g * -1.0", {}), "kept": (b"r", {"swapped": False}), "bits": (b"r", {"format": "rg88"}),
             "fitted": (b"r", {"fit": 128}), "fixed": (b"r", {"width": 64, "height": 256}), "cleared": (b"b", {"format": "rgba8888"})}
    save(folder, {
        "version": 1, "general": {**GENERAL, "orthogonalprojection": {"width": 1280, "height": 720}},
        "camera": {"eye": "0 0 0", "center": "0 0 -1", "up": "0 1 0"},
        "objects": [{"id": 10 * i, "name": name, "image": "models/util/solidlayer.json", "size": "256 128", "scale": "0.5 0.5 1",
                     "origin": f"{160 * i} 360 0", "parallaxDepth": "0 0", "color": "1 1 1",
                     "effects": [{"id": 10 * i + 1, "name": name, "file": f"effects/{name}/effect.json",
                                  "passes": [{"id": 10 * i + 2}, {"id": 10 * i + 3}]}]} for i, name in enumerate(kinds, 1)],
    }, [*(file for name, (shown, settings) in kinds.items() for file in counting(name, shown, **settings)),
        *effect("counter", COUNTER)[1:]])
    whole = (255, 128)
    return {(160 * i, 360): color for i, color in enumerate(
        ((255, *whole), (255, *whole), (0, *whole), (0, *whole), (255, 128, 64), (255, 64, 255), (0, *whole)), 1)}


SPLIT = b"""
varying vec2 v_TexCoord;
uniform sampler2D g_Texture0; // {"hidden":true}
void main() { gl_FragColor = vec4(step(v_TexCoord.x, 0.5), step(0.5, v_TexCoord.x), 0.0, texSample2D(g_Texture0, v_TexCoord).a); }
"""
SEEN = b"""
varying vec2 v_TexCoord;
uniform sampler2D g_Texture1;
void main() { gl_FragColor = texSample2D(g_Texture1, v_TexCoord); }
"""


def unfolded(folder):
    """The sides of this puppet are exchanged. Its effects and other layers get the picture from its file all the same"""
    split = [{"id": 11, "name": "split", "file": "effects/split/effect.json", "passes": [{"id": 12}]}]
    shape = {"image": "models/bent.json", "size": "100 100", "parallaxDepth": "0 0"}
    save(folder, {
        "version": 1, "general": {**GENERAL, "orthogonalprojection": {"width": 1280, "height": 720}},
        "camera": {"eye": "0 0 0", "center": "0 0 -1", "up": "0 1 0"},
        "objects": [
            {**shape, "id": 1, "name": "Split", "origin": "200 360 0", "effects": split},
            {**shape, "id": 2, "name": "Faded", "origin": "500 360 0", "alpha": 0.5, "effects": faded(1.0)},
            {"id": 3, "name": "Seen", "image": "models/util/solidlayer.json", "size": "100 100", "origin": "800 360 0",
             "parallaxDepth": "0 0", "dependencies": [1], "effects": [{
                 "id": 31, "name": "seen", "file": "effects/seen/effect.json",
                 "passes": [{"id": 32, "textures": [None, "_rt_imageLayerComposite_1_a"]}]}]},
        ],
    }, [*bent_files(mirrored=True), *effect("split", SPLIT), *effect("seen", SEEN), *effect("fade", FADE)])
    return {(175, 360): (0, 255, 0), (225, 360): RED, (500, 360): (153, 153, 153), (775, 360): RED, (825, 360): (0, 255, 0)}


def written(folder):
    """Letters are mixed with what's behind them before the effects, so their opacity counts three times"""
    letter = {"text": {"value": "I"}, "font": "systemfont_arial", "pointsize": 72.0, "horizontalalign": "center",
              "verticalalign": "center", "padding": "40 20", "parallaxDepth": "0 0", "size": "100 100"}
    save(folder, {
        "version": 1, "general": {**GENERAL, "orthogonalprojection": {"width": 1280, "height": 720}},
        "camera": {"eye": "0 0 0", "center": "0 0 -1", "up": "0 1 0"},
        "objects": [
            {**letter, "id": 1, "name": "Plain", "color": "1 0 0", "alpha": 0.5, "origin": "200 360 0"},
            {**letter, "id": 2, "name": "Effect", "color": "1 0 0", "alpha": 0.5, "origin": "400 360 0", "effects": faded(1.0)},
            {**letter, "id": 3, "name": "Half", "color": "1 0 0", "origin": "600 360 0", "effects": faded(0.5)},
            {**letter, "id": 4, "name": "Added", "color": "0 0 1", "alpha": 0.5, "origin": "800 360 0", "colorBlendMode": 31},
            {**letter, "id": 5, "name": "Background", "color": "1 0 0", "origin": "1000 360 0", "effects": faded(0.5),
             "opaquebackground": True, "backgroundcolor": "0 1 0"},
            {**letter, "id": 6, "name": "Deep", "color": "1 0 0", "origin": "200 160 50000"},
        ],
    }, effect("fade", FADE))
    return {(200, 360): (153, 26, 26), (400, 360): (77, 45, 45), (600, 360): (153, 26, 26), (800, 360): (51, 51, 179),
            (1000, 360): (153, 26, 26), (960, 360): (26, 153, 26), (560, 360): GREY,
            (200, 560): RED}


PAGE = """<!DOCTYPE html><meta charset="utf-8"><body style="margin:0;background:#333"><script>
const names = %s, cells = {};
names.forEach((name, i) => {
    const cell = document.createElement('div');
    cell.style.cssText = `position:absolute;width:80px;height:80px;left:${40 + 100 * (i %% 12)}px;top:${40 + 100 * Math.floor(i / 12)}px;background:red`;
    document.body.append(cells[name] = cell);
});
const mark = (name, good = true) => { cells[name].style.background = good ? 'lime' : 'red'; };
const picture = (name, address) => { const i = new Image(); i.onload = () => mark(name); i.src = address; };
window.wallpaperPropertyListener = {
    applyUserProperties(p) {
        known = true;
        mark('options', p.number.value === 3 && p.schemecolor.value.split(' ').length === 3);
        picture('chosen', 'file:///' + p.chosen.value);
    },
    applyGeneralProperties(p) { mark('general', p.fps === 30 && p.language.includes('-')); },
    userDirectoryFilesAddedOrChanged(name, files) { files.forEach(file => picture('folder', 'file:///' + file)); }
};
wallpaperRegisterMediaStatusListener(event => mark('media', event.enabled && wallpaperMediaIntegration.PLAYBACK_PAUSED === 2));
let known = false, early = false;
wallpaperRegisterAudioListener(values => { early ||= !known; mark('heard', !early && values.length === 128); });
mark('utilities', wallpaperGetUtilities().isWallpaper());
wallpaperRequestRandomFileForProperty('nothing', (name, file) => mark('random', name === 'nothing' && file === ''));
picture('space', 'with space.svg');
picture('case', 'With Space.SVG');
picture('letters', 'größe#1.svg'.replace('#', '%%23'));
const sound = new Audio('sound.wav');
sound.muted = true;
sound.onloadeddata = () => { sound.currentTime = 1; };
sound.onseeked = () => mark('sound', sound.currentTime === 1);
addEventListener('message', () => mark('frame'));
document.body.append(Object.assign(document.createElement('iframe'), { src: 'frame.html', hidden: true }));
navigator.geolocation.getCurrentPosition(() => {}, () => mark('place'));
localStorage.setItem('a', 'b');
mark('storage', localStorage.getItem('a') === 'b');
setTimeout(() => { open('frame.html'); alert('nobody answers'); location.href = 'frame.html'; mark('stays'); }, 500);
</script>"""


def timed(folder):
    """Events of timelines, effects and puppets, timelines that share their pace, and where scripts find them"""
    key = {"back": {"enabled": False}, "front": {"enabled": False}}

    def timeline(value, events="abc", mode="loop", channels=((0, 30), (0, 0), (0, 0)), **options):
        places = {"a": 0, "b": 10, "c": 30}
        return {"value": value, "animation": {
            **{f"c{i}": [{"frame": frame, "value": channel[frame // 30], **key} for frame in (0, 30)]
               for i, channel in enumerate(channels)},
            "options": {"fps": 30, "length": 30, "mode": mode, "events": [{"name": n, "frame": places[n]} for n in events],
                        **options}}}

    def heard(name, more=""):
        return "let time = 0, step = 0; const note = text => { shared['%s'] = (shared['%s'] || '') + text; };\n" \
               "export function animationEvent(event) { note(event.name); }\n" \
               "export function update() { time += engine.frametime; const mine = thisObject.getAnimation && thisObject.getAnimation(); %s }" \
               % (name, name, more)

    def solid(identifier, name, origin, **settings):
        return {"id": identifier, "name": name, "image": "models/util/solidlayer.json", "size": "20 20", "origin": origin,
                "color": "0 0 0", **settings}

    def noting(identifier, name, more="", **options):
        return solid(identifier, name, {**timeline("0 0 0", **options), "script": heard(name, more)})

    who = lambda name, value: {"value": value, "script":
                               f"export function animationEvent(event) {{ (shared.who = shared.who || []).push('{name}' + event.name); }}"}
    fading = faded({**timeline(1.0, "b", "single", ((1, 0),), name="fading"), **who("setting", 1.0)})
    fading[0]["visible"] = who("effect", True)
    begin = "let first = true; export function update(value) { if (first) shared.begin = value.x === 0 && engine.frametime < 0.05; " \
            "first = false; }"
    given = "export function animationEvent(event, value) { shared.given = value.x > 9 && value.x < 12 && event.frame === 10; " \
            "return new Vec3(500, 0, 0); }\n" \
            "export function update(value) { if (value.x === 500) shared.kept = true; }"
    pace = "let good = 0; export function update(value) { good = Math.abs(value.x - thisLayer.origin.x) < 0.01 ? good + 1 : -999; " \
           "shared.pace = good > 20; }"
    find = """export function update() {
    const layer = thisScene.getLayer('Fading'), material = layer.getEffect(0).getMaterial(0);
    shared.byName = !!material.getAnimation('fading') && !!material.getAnimation('alpha');
    shared.elsewhere = layer.getAnimation('fading') === null && thisScene.getAnimation('fading').name === 'fading';
    const paced = thisScene.getLayer('Paced');
    shared.together = paced.getAnimation('scale') === paced.getAnimation('origin') && paced.getAnimation('scale').name === 'pace';
}"""
    puppets = lambda identifier, name, animation, visible=True, rate=1.0: {
        "id": identifier, "name": name, "image": "models/bent.json", "origin": "-900 300 0", "size": "100 100",
        "alpha": {"value": 1.0, "script": heard(name)},
        "animationlayers": [{"id": 1, "animation": animation, "name": "one", "additive": False, "blend": 1.0, "rate": rate,
                             "visible": {"value": visible, "script": heard(name + " part")}}]}
    objects = [
        noting(1, "loop"), noting(2, "mirror", mode="mirror"), noting(3, "single", mode="single"),
        noting(4, "waiting", mode="single", startpaused=True),
        noting(5, "onto", "if (time > 0.1 && !step++) mine.setFrame(10);", mode="single"),
        noting(6, "over", "if (time > 0.1 && !step++) mine.setFrame(20);", mode="single"),
        noting(7, "back", "mine.rate = -1;"),
        noting(8, "again", "if (time > 1.1 && !step++) { note(' '); mine.play(); }", mode="single"),
        noting(9, "end", "if (time > 0.1 && !step++) mine.setFrame(99);", mode="single"),
        solid(10, "Fading", who("layer", "-500 0 0"), effects=fading),
        solid(11, "Other", who("other", "-500 0 0")),
        solid(12, "Begin", {**timeline("0 0 0"), "script": begin}),
        solid(13, "Given", {**timeline("0 0 0", "b", "single"), "script": given}),
        solid(14, "Paced", timeline("0 0 0", mode="mirror", name="pace", children=[{"key": "scale"}]),
              scale={**timeline("1 1 1", length=7, parent={"key": "origin"}), "script": pace}),
        solid(15, "Find", {"value": "-500 0 0", "script": find}),
        puppets(20, "puppet", 1, rate=2.0), puppets(21, "still", 1, visible=False),
    ]
    starts = {"loop": "abcab", "mirror": "abcb", "back": "aacb", "puppet": "pqpq", "puppet part": "pqpq"}
    whole = {"single": "abc", "onto": "abc", "over": "ac", "end": "ac"}
    answers = [f"(shared['{name}'] || '').startsWith('{text}')" for name, text in {**starts, "again": "abc ab"}.items()]
    answers += [f"shared['{name}'] === '{text}'" for name, text in whole.items()]
    answers += [f"shared['{name}'] === undefined" for name in ("waiting", "still", "still part")]
    answers += ["shared.who.join() === 'layerb,effectb,settingb'"]
    answers += [f"shared.{name} === true" for name in ("begin", "given", "kept", "pace", "byName", "elsewhere", "together")]
    expected = {}
    for index, answer in enumerate(answers):
        x = 30 + index * 30
        objects.append(solid(100 + index, f"Answer {index}", f"{x} 600 0"))
        objects[-1]["color"] = {"value": "0 0 1", "script": f"export function update() {{ return {answer} ? "
                                                            "new Vec3(0, 1, 0) : new Vec3(1, 0, 0); }"}
        expected[x, 120] = GREEN
    save(folder, {
        "version": 1,
        "general": {**GENERAL, "orthogonalprojection": {"width": 1280, "height": 720}, "clearcolor": "0 0 0"},
        "camera": {"eye": "0 0 0", "center": "0 0 -1", "up": "0 1 0"}, "objects": objects,
    }, effect("fade", FADE) + bent_files([("q", 4), ("p", 0)]))
    return expected


def paged(folder):
    """A web page with a square for everything pages are given"""
    names = ["options", "general", "media", "utilities", "random", "space", "case", "letters", "sound", "frame", "place",
             "storage", "stays", "chosen", "folder", "heard"]
    picture = '<svg xmlns="http://www.w3.org/2000/svg" width="9" height="9"/>'
    chosen = folder / "chosen #1"
    (chosen / "deeper").mkdir(parents=True)
    for file in (folder / "with space.svg", folder / "größe#1.svg", chosen / "50% ü.svg", chosen / "deeper" / "a.svg"):
        file.write_text(picture)
    (folder / "frame.html").write_text('<script>parent.postMessage("here", "*")</script><body style="background:red">')
    (folder / "index.html").write_text(PAGE % json.dumps(names))
    with wave.open(str(folder / "sound.wav"), "wb") as sound:
        sound.setnchannels(1), sound.setsampwidth(2), sound.setframerate(8000)
        sound.writeframes(bytes(2 * 8000 * 2))
    option = lambda kind, value, **more: {"order": 1, "text": kind, "type": kind, "value": value, **more}
    (folder / "project.json").write_text(json.dumps({"type": "web", "title": "paged", "file": "index.html", "general": {"supportsaudioprocessing": True, "properties": {
        "number": option("slider", 3, min=0, max=9), "chosen": option("file", str(chosen / "50% ü.svg")),
        "files": option("directory", str(chosen / "deeper" / ".."), mode="fetchall")}}}))
    return {(80 + 100 * (i % 12), 80 + 100 * (i // 12)): GREEN for i in range(len(names))}


def spatial(folder):
    """A 3D scene seen along the path of a camera, with fog and with things drawn from back to front"""
    vertex = b"""
uniform mat4 g_ModelViewProjectionMatrix;
attribute vec3 a_Position;
void main() { gl_Position = mul(vec4(a_Position, 1.0), g_ModelViewProjectionMatrix); }
"""
    paint = lambda color: f"void main() {{ gl_FragColor = vec4({color}, 1.0); }}"
    asked = lambda question: (f"uniform vec3 g_FogDistanceColor;\nuniform vec4 g_FogDistanceParams;\nvoid main() {{\n"
                              f"vec3 a = vec3(1.0, 0.0, 0.0);\n{question}\ngl_FragColor = vec4(a, 1.0);\n}}")
    right = "a = vec3(0.0, 1.0, 0.0);"
    # what it looks like, how it's blended, how close it is, and other settings of its material
    squares = [
        # the first one is closer, so it's drawn after the second one
        [(paint("0.0, 1.0, 0.0"), "translucent", 1, {}), (paint("1.0, 0.0, 0.0"), "translucent", -1, {})],
        # what is opaque comes first
        [(paint("0.0, 1.0, 0.0"), "translucent", -1, {}), (paint("1.0, 0.0, 0.0"), "normal", 1, {})],
        [(asked("a = g_FogDistanceColor;"), "normal", 0, {})],
        [(asked(f"if (g_FogDistanceParams.x == 2.0 && g_FogDistanceParams.y == 6.0) {right}"), "normal", 0, {})],
        [(asked(f"#if FOG_DIST\n{right}\n#endif"), "normal", 0, {"combos": {"FOG": 1}})],
        [(asked(f"#ifndef FOG_DIST\n{right}\n#endif"), "normal", 0, {"combos": {"FOG": 0}})],
        [(asked(f"#if NATIVEBLENDPREP == 2\n{right}\n#endif"), "alphatocoverage", 0, {})],
    ]
    unit = lambda depth: (6 - depth) * 2 * math.tan(math.radians(25)) / 720
    objects, files, expected = [], [("shaders/square.vert", vertex)], {}
    corners = [(-0.5, -0.5, 0), (0.5, -0.5, 0), (0.5, 0.5, 0), (-0.5, 0.5, 0)]
    for column, layers in enumerate(squares):
        expected[100 + 150 * column, 360] = (51, 102, 204) if column == 2 else GREEN
        for fragment, blending, depth, settings in layers:
            name = f"square{len(objects)}"
            size = unit(depth)
            objects.append({"id": 10 + len(objects), "name": name, "model": f"models/{name}.mdl",
                            "origin": f"{(100 + 150 * column - 640) * size} 0 {depth}",
                            "scale": " ".join([str(100 * size)] * 3)})
            files += [(f"models/{name}.mdl", model(f"materials/{name}.json", corners, (0, 0, 1))),
                      (f"shaders/{name}.vert", vertex), (f"shaders/{name}.frag", fragment.encode()),
                      (f"materials/{name}.json", {"passes": [{
                          "shader": name, "blending": blending, "cullmode": "nocull", "depthtest": "disabled",
                          "depthwrite": "disabled", **settings}]})]

    # the second part of the model is opaque, so it's drawn first. These two are the same as in the first column
    size = unit(0)
    objects.append({"id": 49, "name": "Parts", "model": "models/parts.mdl", "origin": f"{510 * size} 0 0",
                    "scale": " ".join([str(100 * size)] * 3)})
    files += [("models/parts.mdl", model(["materials/square0.json", "materials/opaque.json"], corners, (0, 0, 1))),
              ("materials/opaque.json", {"passes": [{"shader": "square1", "blending": "normal", "cullmode": "nocull"}]})]
    expected[1150, 360] = GREEN

    # a sprite in a group that is turned and scaled
    objects += [{"id": 50, "name": "Group", "origin": "0 1 0", "angles": "0 1.5707963 0", "scale": "0.5 0.5 0.5"},
                {"id": 51, "name": "Sprite", "particle": "particles/sprite.json", "parent": 50, "origin": "0 0 2"}]
    expected[int(640 + 1 / unit(0)), int(360 - 1 / unit(0))] = GREEN
    files += [("particles/sprite.json", {
        "material": "materials/sprite.json", "maxcount": 1, "starttime": 1, "emitter": [
            {"id": 1, "name": "sphererandom", "rate": 100, "distancemin": 0, "distancemax": 0, "directions": "1 1 1"}],
        "initializer": [{"id": 2, "name": "lifetimerandom", "min": 100, "max": 100},
                        {"id": 3, "name": "sizerandom", "min": 1, "max": 1},
                        {"id": 4, "name": "colorrandom", "min": "0 255 0", "max": "0 255 0"}],
        "renderer": [{"id": 5, "name": "sprite"}]}),
        ("materials/sprite.json", {"passes": [{
            "shader": "genericparticle", "blending": "translucent", "cullmode": "nocull", "depthtest": "disabled",
            "depthwrite": "disabled", "textures": ["util/white"], "combos": {"FOG": 0}}]})]

    still = lambda *values: {f"c{i}": [{"frame": 0, "value": value}] for i, value in enumerate(values)}
    files.append(("scripts/paths.json", {"paths": [{
        "id": 1, "name": "Path", "eye": still(0, 0, 6), "center": still(0, 0, 0), "up": still(0, 1, 0),
        "fov": still(50)["c0"], "options": {"fps": 30, "length": 30, "mode": "single"}}]}))
    # the place of the camera itself doesn't count
    objects.append({"id": 60, "name": "Camera", "camera": "default", "path": "scripts/paths.json", "origin": "3 2 1",
                    "angles": "0 1 0", "fov": 90.0})
    save(folder, {
        "version": 1,
        "general": {**GENERAL, "clearcolor": "0 0 0", "transparentsorting": True, "fogdistance": True,
                    "fogdistancestart": 2.0, "fogdistanceend": 8.0, "fogdistancecolor": "0.2 0.4 0.8"},
        "camera": {"eye": "0 0 30", "center": "0 0 0", "up": "0 1 0"}, "objects": objects,
    }, files)
    return expected


def turned(folder):
    """Layers of a flat scene turned around every axis, in uneven groups and with an alignment, and a model far in front"""
    colors = b"""
varying vec2 v_TexCoord;
uniform sampler2D g_Texture0; // {"hidden":true}
void main() { gl_FragColor = vec4(0.2 + 0.6 * step(0.5, v_TexCoord.x), 0.2 + 0.6 * step(0.5, v_TexCoord.y), 0.5, 1.0); }
"""
    material = lambda shader, depth: {"passes": [{"shader": shader, "blending": "normal", "cullmode": "nocull",
                                                  "depthtest": depth, "depthwrite": depth}]}
    half = 3.14159265

    def layer(identifier, x, y, angles, **settings):
        return {"id": identifier, "name": f"Layer {identifier}", "image": "models/colors.json", "origin": f"{x} {y} 0",
                "size": "100 80", "scale": "1 1 1", "angles": angles, "parallaxDepth": "0 0", **settings}

    corners = [(-0.5, -0.5, 0), (0.5, -0.5, 0), (0.5, 0.5, 0), (-0.5, 0.5, 0)]
    plane = lambda identifier, x, z: {"id": identifier, "name": f"Model {identifier}", "model": "models/plane.mdl",
                                      "origin": f"{x} 180 {z}", "scale": "100 100 100"}
    save(folder, {
        "version": 1,
        "general": {**GENERAL, "clearcolor": "0 0 0", "orthogonalprojection": {"width": 1280, "height": 720}},
        "camera": {"eye": "0 0 0", "center": "0 0 -1", "up": "0 1 0"},
        "objects": [
            layer(1, 80, 540, "0 0 0"), layer(2, 240, 540, f"{half} 0 0"), layer(3, 400, 540, "1 0 0"),
            layer(4, 560, 540, "0 1 0"), layer(5, 720, 540, "1 0.6 0"),
            {"id": 10, "name": "Group", "origin": "880 540 0", "angles": "0 0 0", "scale": "1.5 0.5 1"},
            layer(11, 10, 15, "0 0 0.5", parent=10),
            layer(12, 1040, 540, "0 0 0.6", alignment="left", size="60 40", scale="1.2 0.8 1"),
            plane(20, 200, 1500), plane(21, 400, -1500), plane(22, 600, 2100),
        ],
    }, [("models/colors.json", {"material": "materials/colors.json"}), ("materials/colors.json", material("colors", "disabled")),
        ("shaders/colors.vert", VERTEX), ("shaders/colors.frag", colors),
        ("models/plane.mdl", model("materials/plane.json", corners, (0, 0, 1))),
        ("materials/plane.json", material("plane", "enabled")), ("shaders/plane.vert", VERTEX),
        ("shaders/plane.frag", b"void main() { gl_FragColor = vec4(0.0, 1.0, 0.0, 1.0); }")])

    blue, pink, green, yellow, black = (51, 51, 128), (204, 51, 128), (51, 204, 128), (204, 204, 128), (0, 0, 0)
    return {(55, 170): blue, (105, 170): pink, (55, 190): green, (105, 190): yellow, (215, 170): green, (265, 190): pink,
            (375, 170): blue, (400, 148): black, (400, 212): black, (520, 180): black, (545, 170): blue,
            (695, 170): blue, (745, 190): yellow, (720, 148): black,
            (880, 172): blue, (815, 170): blue, (940, 170): yellow, (1070, 155): pink,
            (200, 540): GREEN, (400, 540): GREEN, (600, 540): black}


def distant(folder):
    """A flat scene that is higher than the screen. Perspective goes by the part that is seen. A layer without a picture is as
    big as the scene is high and adds what its effect draws, the setting of the effect has a number that starts with 0"""
    light = b"""
uniform float u_light; // {"material":"light","default":0.5,"range":[0,01]}
void main() { gl_FragColor = vec4(u_light, 0.0, 0.0, 0.5); }
"""
    solid = {"image": "models/util/solidlayer.json", "size": "40 40", "origin": "560 820 -350.7", "parallaxDepth": "0 0"}
    save(folder, {
        "version": 1,
        "general": {**GENERAL, "orthogonalprojection": {"width": 720, "height": 1440}, "perspectiveoverridefov": 60.0},
        "camera": {"eye": "0 0 0", "center": "0 0 -1", "up": "0 1 0"},
        "objects": [
            {**solid, "id": 1, "name": "Far", "color": "1 0 0", "perspective": True},
            {**solid, "id": 2, "name": "Flat", "color": "0 1 0"},
            # scripts know the size of the screen and of the scene, and where the mouse is on both
            {**solid, "id": 6, "name": "Asked", "origin": "500 600 0", "color": "1 0 0", "visible": {"value": False, "script":
                "export function update() { const s = engine.screenResolution, c = engine.canvasSize, m = input.cursorScreenPosition, "
                "w = input.cursorWorldPosition; return s.x === 1280 && s.y === 720 && c.x === 720 && c.y === 1440 && engine.isLandscape() "
                "&& !engine.isPortrait() && m.x === 320 && m.y === 360 && w.x === 180 && w.y !== 720 && Math.abs(w.y - 720) < 0.001; }"}},
            # neither of these may take the others with it
            {**solid, "id": 4, "name": "Tiny", "size": "0.4 0.4", "origin": "360 1000 0"},
            {**solid, "id": 5, "name": "Huge", "size": "70000 4", "origin": "360 560 0", "color": "0 0 1"},
            {"id": 3, "name": "Light", "shape": "quad", "origin": "160 720 0", "scale": "0.1 0.1 1", "color": "0 1 0",
             "alpha": 0.1, "parallaxDepth": "0 0",
             "effects": [{"id": 100, "name": "Light", "file": "effects/light/effect.json", "passes": [{"id": 101}]}]},
        ],
    }, effect("light", light))
    lit = (115, 51, 51)
    return {(818, 271): RED, (803, 271): RED, (795, 271): GREY, (995, 182): GREEN, (284, 360): lit, (165, 240): lit,
            (404, 480): lit, (145, 360): GREY, (284, 500): GREY, (640, 644): BLUE, (889, 573): RED}


def composed(folder):
    """Layers inside of composition layers are drawn into their picture: cut off at its edges, with its effects, and where
    it is in the order. Hues of scripts go around once from 0 to 1"""
    solid = {"image": "models/util/solidlayer.json", "size": "100 100", "parallaxDepth": "0 0", "color": "1 0 0"}
    compose = {"image": "models/util/composelayer.json", "size": "200 200", "parallaxDepth": "0 0"}
    half = [{"id": 100, "name": "Fade", "file": "effects/fade/effect.json",
             "passes": [{"id": 101, "constantshadervalues": {"alpha": 0.5}}]}]
    save(folder, {
        "version": 1, "general": {**GENERAL, "orthogonalprojection": {"width": 1280, "height": 720}},
        "camera": {"eye": "0 0 0", "center": "0 0 -1", "up": "0 1 0"},
        "objects": [
            # drawn before the layer it's in, half of it is outside
            {**solid, "id": 11, "name": "Early", "origin": "100 50 0", "parent": 10},
            {**compose, "id": 10, "name": "Empty", "origin": "200 500 0", "copybackground": False, "effects": half},
            {**solid, "id": 12, "name": "Over", "size": "40 40", "origin": "280 560 0", "color": "1 1 1"},
            {"id": 13, "name": "Group", "origin": "-50 -50 0", "parent": 10},
            {**solid, "id": 14, "name": "Late", "size": "60 60", "origin": "0 0 0", "color": "0 1 0", "parent": 13},
            # one in another, both turned and without effects
            {**compose, "id": 20, "name": "Outer", "origin": "600 500 0", "angles": "0 0 1.5707963"},
            {**compose, "id": 21, "name": "Inner", "size": "100 100", "origin": "50 0 0", "parent": 20},
            {**solid, "id": 22, "name": "Deep", "size": "40 40", "origin": "50 0 0", "color": "0 0 1", "parent": 21},
            # nothing of what's behind it can be seen in it, not even with an effect that shows more
            {**solid, "id": 30, "name": "Behind", "origin": "1000 500 0"},
            {**compose, "id": 31, "name": "Nothing", "origin": "1000 500 0", "copybackground": False, "effects": [
                {"id": 102, "name": "Mark", "file": "effects/mark/effect.json",
                 "passes": [{"id": 103, "constantshadervalues": {"mark": "0 0 1"}}]}]},
            {**solid, "id": 40, "name": "Hue", "origin": "200 200 0", "color": {"value": "1 0 0", "script":
                "import * as WEColor from 'WEColor';\nexport function update() { "
                "const c = WEColor.rgb2hsv(new Vec3(0, 1, 0)); return WEColor.hsv2rgb({x: c.x + 1.3333333, y: c.y, z: c.z}); }"}},
        ],
    }, [*effect("fade", FADE), *effect("mark", MARK)])
    return {(265, 200): (153, 26, 26), (255, 145): (153, 26, 26), (290, 200): (153, 26, 26), (310, 200): GREY,
            (280, 160): (255, 255, 255), (150, 270): (26, 153, 26), (185, 270): GREY,
            (600, 113): GREY, (600, 133): BLUE, (600, 165): GREY, (600, 185): GREY, (200, 520): BLUE, (1000, 220): RED}


def pointed(folder):
    """Particles start at the first control point, which counts upwards, can be a place in the scene, and can be changed by
    the layer. They are pulled to points nearby, and rings are placed around them"""
    def system(points=None, emitter=None, initializers=(), **more):
        return {"maxcount": 1, "starttime": 1, "material": "materials/dot.json",
                "emitter": [{"id": 1, "name": "sphererandom", "rate": 50, "distancemin": 0, "distancemax": 0,
                             **(emitter or {})}],
                "controlpoint": [{"id": i, "flags": flags, "offset": offset}
                                 for i, (offset, flags) in (points or {}).items()],
                "initializer": [{"id": 2, "name": "sizerandom", "min": 24, "max": 24},
                                {"id": 3, "name": "lifetimerandom", "min": 100, "max": 100}, *initializers],
                "operator": [{"id": 4, "name": "movement", "gravity": "0 0 0", "drag": 0}],
                "renderer": [{"id": 5, "name": "sprite"}], **more}

    def ring(**settings):
        return {"id": 6, "name": "mapsequencearoundcontrolpoint", "count": 4, **settings}

    pull = {"id": 7, "name": "controlpointattract", "controlpoint": 1, "scale": 400, "threshold": 100}
    still = system()["operator"]
    # scripts start later than particles, so there have to be new ones
    brief = [{"id": 10, "name": "lifetimerandom", "min": 0.2, "max": 0.2}]
    systems = {
        "first": (system({0: ("60 40 0", 0)}), {}),
        "none": (system({0: ("60 40 0", 0)}, {"controlpoint": -1}), {}),
        "place": (system({0: ("700 560 0", 2)}), {"angles": "0 0 1", "scale": "2 1 1"}),
        "changed": (system({0: ("60 40 0", 0)}), {"instanceoverride": {"id": 8, "controlpoint0": "-60 -40 0"}}),
        "driven": (system({0: ("60 40 0", 0)}, initializers=brief, maxcount=4), {"instanceoverride": {"id": 9, "controlpoint0": {
            "value": "0 0 0", "script": "export function update(value) { value.y = -60; return value; }"}}}),
        # around a point that isn't where they start: 50 away from it, half of the circle
        "around": (system({1: ("0 -50 0", 0)}, maxcount=3, initializers=[
            ring(controlpoint=1, count=2, bounds="0 0.5")]), {}),
        # the one that's too far away stays
        "near": (system({1: ("0 -60 0", 0)}, operator=[*still, pull]), {}),
        "far": (system({1: ("0 -110 0", 0)}, operator=[*still, pull]), {}),
    }
    save(folder, {
        "version": 1, "general": {**GENERAL, "orthogonalprojection": {"width": 1280, "height": 720}},
        "camera": {"eye": "0 0 0", "center": "0 0 -1", "up": "0 1 0"},
        "objects": [{"id": i + 1, "name": name, "particle": f"particles/{name}.json", "scale": "1 1 1",
                     "origin": f"{160 + 300 * (i % 4)} {520 - 340 * (i // 4)} 0", **layer}
                    for i, (name, (_, layer)) in enumerate(systems.items())],
    }, [("materials/dot.json", {"passes": [{"shader": "genericparticle", "blending": "translucent", "cullmode": "nocull",
                                             "depthtest": "disabled", "depthwrite": "disabled", "textures": ["util/white"]}]}),
        *((f"particles/{name}.json", data) for name, (data, _) in systems.items())])
    white = (255, 255, 255)
    return {(220, 160): white, (160, 200): GREY, (220, 240): GREY, (460, 200): white, (520, 160): GREY,
            (700, 160): white, (760, 200): GREY, (1000, 240): white, (1060, 200): GREY, (1120, 160): GREY,
            (160, 600): white, (220, 500): GREY, (160, 540): GREY,
            (460, 540): white, (510, 590): white, (460, 640): white, (410, 590): GREY,
            (760, 540): GREY, (1060, 540): white}


def attracting(folder):
    """A particle pulled to a point without a scale uses 512, and one 600 away does not move when the threshold is left out"""
    def system(pull, distance):
        return {"maxcount": 1, "starttime": 1, "material": "materials/dot.json",
                "emitter": [{"id": 1, "name": "sphererandom", "rate": 50, "distancemin": 0, "distancemax": 0,
                             "directions": "1 1 0", "origin": "0 0 0"}],
                "controlpoint": [{"id": 0, "flags": 0, "offset": "0 0 0"},
                                 {"id": 1, "flags": 0, "offset": f"{distance} 0 0"}],
                "initializer": [{"id": 2, "name": "sizerandom", "min": 80, "max": 80},
                                {"id": 3, "name": "lifetimerandom", "min": 100, "max": 100},
                                {"id": 4, "name": "colorrandom", "min": "255 255 255", "max": "255 255 255"},
                                {"id": 5, "name": "velocityrandom", "min": "0 0 0", "max": "0 0 0"},
                                {"id": 6, "name": "rotationrandom", "min": "0 0 0", "max": "0 0 0"}],
                "operator": [{"id": 7, "name": "movement", "gravity": "0 0 0", "drag": 4},
                             {"id": 8, "name": "controlpointattract", "controlpoint": 1, **pull}],
                "renderer": [{"id": 9, "name": "sprite"}]}

    systems = {"scaled": (system({"threshold": 512}, 200), "200 400"),
               "reached": (system({"scale": 1000}, 600), "700 400")}
    save(folder, {
        "version": 1, "general": {**GENERAL, "orthogonalprojection": {"width": 1280, "height": 720}, "clearcolor": "0 0 0"},
        "camera": {"eye": "0 0 0", "center": "0 0 -1", "up": "0 1 0"},
        "objects": [{"id": i + 1, "name": name, "particle": f"particles/{name}.json", "origin": f"{place} 0",
                     "visible": True} for i, (name, (_, place)) in enumerate(systems.items())],
    }, [("materials/dot.json", {"passes": [{"shader": "genericparticle", "blending": "translucent", "cullmode": "nocull",
                                            "depthtest": "disabled", "depthwrite": "disabled", "textures": ["util/white"]}]}),
        *((f"particles/{name}.json", data) for name, (data, _) in systems.items())])
    return {(398, 320): (255, 255, 255), (700, 320): (255, 255, 255)}


def bright(folder):
    """What is brighter than white glows in scenes with HDR, and the brightness of a layer makes it so"""
    save(folder, {
        "version": 1,
        "general": {**GENERAL, "orthogonalprojection": {"width": 1280, "height": 720}, "clearcolor": "0 0 0", "hdr": True,
                    "bloom": True, "bloomhdrstrength": 0.75, "bloomhdrthreshold": 1.0, "bloomhdrfeather": 0.1,
                    "bloomhdrscatter": 0.85, "bloomhdriterations": 5},
        "camera": {"eye": "0 0 0", "center": "0 0 -1", "up": "0 1 0"},
        "objects": [{"id": 1, "name": "Bright", "image": "models/util/solidlayer.json", "size": "60 60",
                     "color": "1 1 1", "brightness": 4.0, "origin": "640 360 0"},
                    {"id": 2, "name": "White", "image": "models/util/solidlayer.json", "size": "60 60",
                     "color": "1 1 1", "origin": "240 360 0"}],
    })
    return {(640, 360): (255, 255, 255), (680, 360): (108, 108, 108), (740, 360): (0, 0, 0), (240, 360): (255, 255, 255),
            (280, 360): (0, 0, 0)}


def overbright(folder):
    """Shaders know if the scene keeps more than white, and the brightness of a material counts then"""
    corners = [(-0.5, -0.5, 0), (0.5, -0.5, 0), (0.5, 0.5, 0), (-0.5, 0.5, 0)]
    settings = {"blending": "normal", "cullmode": "nocull", "depthtest": "disabled", "depthwrite": "disabled"}
    lamp = lambda brightness: {"passes": [{
        **settings, "shader": "generic4", "textures": ["util/white"], "combos": {"LIGHTING": 0, "FOG": 0},
        "constantshadervalues": {"color": "0.1 0.1 0.1", "brightness": brightness}}]}
    names = ("dim", "lit", "asks")
    save(folder, {
        "version": 1,
        "general": {**GENERAL, "orthogonalprojection": None, "clearcolor": "0 0 0", "hdr": True, "bloom": True,
                    "bloomhdrstrength": 0.0, "bloomhdrthreshold": 100.0},
        "camera": {"eye": f"0 0 {3.6 / math.tan(math.radians(25))}", "center": "0 0 0", "up": "0 1 0"},
        "objects": [{"id": 1 + i, "name": name, "model": f"models/{name}.mdl", "origin": f"{(240 + 400 * i - 640) / 100} 0 0",
                     "scale": "1 1 1"} for i, name in enumerate(names)],
    }, [(f"models/{name}.mdl", model(f"materials/{name}.json", corners, (0, 0, 1))) for name in names] + [
        ("materials/dim.json", lamp(1)), ("materials/lit.json", lamp(4)),
        ("materials/asks.json", {"passes": [{**settings, "shader": "asks"}]}),
        ("shaders/asks.vert", b"""uniform mat4 g_ModelMatrix;
uniform mat4 g_ViewProjectionMatrix;
attribute vec3 a_Position;
void main() { gl_Position = mul(mul(vec4(a_Position, 1.0), g_ModelMatrix), g_ViewProjectionMatrix); }
"""), ("shaders/asks.frag", b"""void main() {
#if HDR == 1
	gl_FragColor = vec4(0.2, 0.6, 0.4, 1.0);
#else
	gl_FragColor = vec4(1.0, 0.0, 0.0, 1.0);
#endif
}
""")])
    return {(240, 360): (26, 26, 26), (640, 360): (102, 102, 102), (1040, 360): (51, 153, 102)}


def shadowed(folder):
    """A square throws a shadow on the wall behind it, and another one doesn't because it isn't allowed to"""
    material = {"passes": [{"shader": "generic4", "blending": "normal", "cullmode": "nocull", "depthtest": "enabled",
                            "depthwrite": "enabled", "textures": ["util/white"]}]}
    corners = [(-0.5, -0.5, 0), (0.5, -0.5, 0), (0.5, 0.5, 0), (-0.5, 0.5, 0)]
    tilt = 1.2
    square = lambda identifier, x, **settings: {
        "id": identifier, "name": f"Square {identifier}", "model": "models/square.mdl",
        "origin": f"{(x - 640) / 100 - 1.5 / math.tan(tilt) + 0.35} 2.4 1.5", "scale": "0.4 0.4 0.4", **settings}
    save(folder, {
        "version": 1,
        "general": {**GENERAL, "orthogonalprojection": None, "clearcolor": "0 0 0", "ambientcolor": "0.2 0.2 0.2",
                    "skylightcolor": "0.2 0.2 0.2", "lightconfig": {"directional": 1, "directionalshadow": 1}},
        "camera": {"eye": f"0 0 {3.6 / math.tan(math.radians(25))}", "center": "0 0 0", "up": "0 1 0"},
        "objects": [
            {"id": 1, "name": "Wall", "model": "models/square.mdl", "origin": "0 0 0", "scale": "30 18 1"},
            square(2, 80), square(3, 400, castshadow=False),
            {"id": 4, "name": "Light", "light": "ldirectional", "origin": "0 0 5", "angles": f"0 {tilt} 0",
             "scale": "1 1 1", "color": "1 1 1", "intensity": 2.0, "radius": 5.0, "castshadow": True,
             "cascadedistance0": 5.0, "cascadedistance1": 15.0, "cascadedistance2": 50.0},
        ],
    }, [("models/square.mdl", model("materials/square.json", corners, (0, 0, 1))), ("materials/square.json", material)])
    return {(603, 233): (201, 201, 201), (115, 120): (51, 51, 51), (435, 120): (201, 201, 201)}


def beaming(folder):
    """The light of a lamp can be seen in the air, in front of everything that has no depth"""
    save(folder, {
        "version": 1,
        "general": {**GENERAL, "orthogonalprojection": {"width": 1280, "height": 720}, "clearcolor": "0 0 0",
                    "lightconfig": {"point": 1}},
        "camera": {"eye": "0 0 0", "center": "0 0 -1", "up": "0 1 0"},
        "objects": [{"id": 1, "name": "Lamp", "light": "lpoint", "origin": "640 360 0", "scale": "1 1 1",
                     "color": "1 0.5 0.25", "intensity": 4.0, "radius": 300.0, "exponent": 2.0, "density": 2.0,
                     "volumetricsexponent": 1.0, "castshadow": False, "castvolumetrics": True}],
    })
    return {(640, 340): (52, 26, 12), (640, 260): (41, 20, 9), (640, 200): (30, 14, 6), (640, 40): (0, 0, 0)}


def pyramid(size=64):
    """A texture that is green, and red in its biggest version"""
    levels = []
    while size:
        color = bytes((*(GREEN if levels else RED), 255))
        levels.append(struct.pack("<5i", size, size, 0, 0, size * size * 4) + color * (size * size))
        size //= 2
    return (b"TEXV0005\0TEXI0001\0" + struct.pack("<7i", 0, 0, *[64] * 4, 0) + b"TEXB0003\0"
            + struct.pack("<3i", 1, -1, len(levels)) + b"".join(levels))


def reduced(folder):
    """With settings for slower computers: smaller textures, no reflections and no glow. But with smooth edges, as there's a
    model somewhere"""
    shader = lambda color: ("varying vec2 v_TexCoord;\nuniform sampler2D g_Texture0;\nuniform vec4 g_Texture0Resolution;\n"
                            f"void main() {{ gl_FragColor = vec4({color}, 1.0); }}").encode()
    material = lambda name, texture: {"passes": [{"shader": name, "blending": "normal", "cullmode": "nocull",
                                                  "depthtest": "disabled", "depthwrite": "disabled", "textures": [texture]}]}
    objects = [
        # ends in the middle of a pixel
        {"id": 1, "name": "Edge", "image": "models/util/solidlayer.json", "color": "1 1 1", "size": "101 100",
         "origin": "200 360 0"},
        {"id": 2, "name": "Hidden", "model": "models/plane.mdl", "origin": "0 0 0", "visible": False}]
    files = [("materials/colors.tex", pyramid())]
    for index, (name, texture, color) in enumerate((
            ("smaller", "colors", "texSample2DLod(g_Texture0, vec2(0.5, 0.5), 0.0).rgb"),
            ("told", "colors", "g_Texture0Resolution.x == 64.0 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0)"),
            ("mirror", "_rt_MipMappedFrameBuffer", "texSample2DLod(g_Texture0, vec2(0.16, 0.5), 0.0).rgb + vec3(0.0, 0.0, 1.0)"))):
        objects.append({"id": 10 + index, "name": name, "image": f"models/{name}.json", "size": "100 100",
                        "origin": f"{500 + 200 * index} 360 0"})
        files += [(f"models/{name}.json", {"material": f"materials/{name}.json"}), (f"materials/{name}.json", material(name, texture)),
                  (f"shaders/{name}.vert", VERTEX), (f"shaders/{name}.frag", shader(color))]
    corners = [(-0.5, -0.5, 0), (0.5, -0.5, 0), (0.5, 0.5, 0), (-0.5, 0.5, 0)]
    save(folder, {
        "version": 1,
        "general": {**GENERAL, "orthogonalprojection": {"width": 1280, "height": 720}, "clearcolor": "0 0 0", "bloom": True,
                    "bloomstrength": 2.0, "bloomthreshold": 0.5},
        "camera": {"eye": "0 0 0", "center": "0 0 -1", "up": "0 1 0"}, "objects": objects,
    }, files + [("models/plane.mdl", model("materials/told.json", corners, (0, 0, 1)))])
    return {(200, 360): (255, 255, 255), (149, 360): (128, 128, 128), (250, 360): (128, 128, 128), (147, 360): (0, 0, 0),
            (500, 360): GREEN, (700, 360): GREEN, (900, 360): BLUE}


def dimmed(folder):
    """The scene with HDR gets the simple glow, and the strength of the editor as it has none of its own"""
    bright(folder)
    return {(640, 360): (255, 255, 255), (670, 360): (68, 68, 68), (680, 360): (39, 39, 39), (690, 360): (18, 18, 18),
            (740, 360): (0, 0, 0)}


# these are drawn with settings of their own
QUALITY = {
    "reduced": ["--msaa", "x4", "--texture-resolution", "half", "--post-processing", "disabled", "--reflections", "off"],
    "dimmed": ["--post-processing", "enabled"],
}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("engine", type=Path)
    parser.add_argument("--keep", type=Path, help="write the scenes and pictures into this new folder")
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix="lwe-scenes-") as temporary:
        root = (args.keep or Path(temporary) / "scenes").resolve()
        scenes = (flat, deep, hidden, moved, sized, zoomed, shaken, particles, chance, scripted, glowing, started, answering,
                  layered, switched, placed, buffered, unfolded, written, paged, timed, spatial, turned, distant, composed,
                  pointed, attracting, bright, overbright, shadowed, beaming, reduced, dimmed)
        expected = {scene.__name__: scene(root / scene.__name__) for scene in scenes}
        capture = [sys.executable, Path(__file__).with_name("capture.py"), "--out", root, "--engine",
                   f"picture={args.engine.resolve()}", "--times", "2", "--jobs", "8", "--force", "--pointer", "320,360"]
        runs = [(QUALITY[name], [name]) for name in QUALITY] + [([], [name for name in expected if name not in QUALITY])]
        drawing = [subprocess.Popen([*capture, *(f"--extra={option}" for option in options), *(root / name for name in names)],
                                    stdout=subprocess.DEVNULL) for options, names in runs]
        # all of them have to end, or the folder is gone while one still draws
        if any([run.wait() for run in drawing]):
            sys.exit("drawing the scenes failed")
        wrong = 0
        for name, colors in expected.items():
            picture = root / name / "picture-2.png"
            if not picture.exists():
                print(f"{name}: no picture")
                wrong += 1
                continue
            image = Image.open(picture).convert("RGB")
            for place, color in colors.items():
                found = image.getpixel(place)
                good = all(abs(a - b) < 12 for a, b in zip(found, color))
                wrong += not good
                print(f"{name} {place}: {'ok' if good else f'expected {color}, found {found}'}")
    sys.exit(1 if wrong else 0)


if __name__ == "__main__":
    main()
