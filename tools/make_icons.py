"""The icons of the kit as fonts: every stroke path of icons.txt becomes a filled outline, one font per line weight.

Usage: python make_icons.py <icons.txt> <out folder> [name]        (needs fontTools and shapely)

An app makes its own the same way, with a name of its own, loads them through `Look.fonts` and shows icon n as
`buk.Icon.Own { face: buk.FACE_APP, code: 0xE000 + n }`.


Blood draws no stroked paths of its own on Windows. A glyph takes the colour of the text style it stands in, also under
the pointer, and is as sharp as text at every scale. Icon n of icons.txt is the character U+E000 + n in every font.
"""
import sys
from pathlib import Path
from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.pens.recordingPen import RecordingPen
from fontTools.svgLib.path import parse_path
from shapely.geometry import LineString, Point
from shapely.ops import unary_union

# The line on the 24 grid: normal, in marks, checks in circles, boxes of a pick list.
WEIGHTS = [("icon17", 1.7), ("icon20", 2.0), ("icon24", 2.4), ("icon28", 2.8)]
UPM = 2400
GRID = 24.0
STEPS = 24


def curve(points, t):
    while len(points) > 1:
        points = [((1 - t) * a[0] + t * b[0], (1 - t) * a[1] + t * b[1]) for a, b in zip(points, points[1:])]
    return points[0]


def lines(path):
    pen = RecordingPen()
    parse_path(path, pen)
    out, now = [], []
    for name, args in pen.value:
        if name == "moveTo":
            if now: out.append(now)
            now = [args[0]]
        elif name == "lineTo":
            now.append(args[0])
        elif name in ("curveTo", "qCurveTo"):
            hull = [now[-1], *args]
            now += [curve(hull, i / STEPS) for i in range(1, STEPS + 1)]
        elif name == "closePath":
            now.append(now[0])
            out.append(now)
            now = [now[0]]
        elif name == "endPath":
            out.append(now)
            now = []
    if len(now) > 1: out.append(now)
    return [line for line in out if line]


def outline(path, weight):
    shapes = []
    for line in lines(path):
        flat = [line[0]] + [b for a, b in zip(line, line[1:]) if abs(a[0] - b[0]) + abs(a[1] - b[1]) > 1e-6]
        if len(flat) == 1:
            shapes.append(Point(flat[0]).buffer(weight / 2, quad_segs=16))
        else:
            shapes.append(LineString(flat).buffer(weight / 2, quad_segs=16, cap_style="round", join_style="round"))
    shape = unary_union(shapes).simplify(0.004)
    return list(shape.geoms) if hasattr(shape, "geoms") else [shape]


def glyph(path, weight):
    pen = TTGlyphPen(None)
    scale = UPM / GRID
    # y goes down on the grid and up in a font; the grid is the em box from the baseline up.
    for polygon in outline(path, weight):
        for ring, outer in [(polygon.exterior, True), *[(hole, False) for hole in polygon.interiors]]:
            points = [(round(x * scale), round((GRID - y) * scale)) for x, y in ring.coords[:-1]]
            area = sum(a[0] * b[1] - b[0] * a[1] for a, b in zip(points, points[1:] + points[:1]))
            if (area < 0) != outer: points.reverse()
            pen.moveTo(points[0])
            for point in points[1:]: pen.lineTo(point)
            pen.closePath()
    return pen.glyph()


def main(source, out, kit="Kit"):
    icons = [line.split(None, 1) for line in Path(source).read_text("utf-8").splitlines() if line.strip()]
    Path(out).mkdir(parents=True, exist_ok=True)
    for name, weight in WEIGHTS:
        order = [".notdef", "space"] + [icon for icon, _ in icons]
        builder = FontBuilder(UPM, isTTF=True)
        builder.setupGlyphOrder(order)
        builder.setupCharacterMap({0x20: "space"} | {0xE000 + i: icon for i, (icon, _) in enumerate(icons)})
        empty = TTGlyphPen(None).glyph()
        glyphs = {".notdef": empty, "space": empty} | {icon: glyph(path, weight) for icon, path in icons}
        builder.setupGlyf(glyphs)
        table = builder.font["glyf"]
        builder.setupHorizontalMetrics({g: (UPM, getattr(table[g], "xMin", 0) or 0) for g in order})
        builder.setupHorizontalHeader(ascent=UPM, descent=0)
        family = f"{kit} {name}"
        builder.setupNameTable({"familyName": family, "styleName": "Regular", "uniqueFontIdentifier": family,
                                "fullName": family, "psName": f"{kit}-{name}", "version": "Version 1.0"})
        builder.setupOS2(sTypoAscender=UPM, sTypoDescender=0, sTypoLineGap=0, usWinAscent=UPM, usWinDescent=0,
                         sxHeight=UPM, sCapHeight=UPM)
        builder.setupPost()
        builder.font["head"].created = builder.font["head"].modified = 3000000000
        builder.font.recalcTimestamp = False
        builder.save(Path(out) / f"{name}.ttf")
        print(name, (Path(out) / f"{name}.ttf").stat().st_size)


if __name__ == "__main__":
    main(*sys.argv[1:4])
