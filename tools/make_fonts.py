"""Static cuts of Hanken Grotesk: one file per weight and tracking the kit uses.

Usage: python make_fonts.py <HankenGrotesk.ttf> <out folder>
The tracking is in the advance widths (thousandths of an em), because Blood's Windows text code has no letter spacing.
"""
import sys
from pathlib import Path
from fontTools.ttLib import TTFont
from fontTools.varLib import instancer

CUTS = [("text", 400, 0), ("strong", 500, 0), ("title", 600, 0), ("h1", 600, -35), ("h2", 600, -20), ("h3", 600, -10), ("bold", 700, 0), ("brand", 700, -20)]

def cut(source, name, weight, track, out):
    font = instancer.instantiateVariableFont(TTFont(source), {"wght": weight}, inplace=False)
    marks = set()
    if "GDEF" in font and font["GDEF"].table.GlyphClassDef:
        marks = {g for g, c in font["GDEF"].table.GlyphClassDef.classDefs.items() if c == 3}
    if track:
        metrics = font["hmtx"].metrics
        for glyph, (advance, bearing) in metrics.items():
            if advance > 0 and glyph not in marks:
                metrics[glyph] = (max(0, advance + track), bearing)
    family = f"Kit Grotesk {name}"
    for record in list(font["name"].names):
        if record.nameID in (16, 17, 21, 22, 25) or record.nameID > 255:
            font["name"].removeNames(nameID=record.nameID)
    for record in font["name"].names:
        if record.nameID in (1, 4): record.string = family
        elif record.nameID == 2: record.string = "Regular"
        elif record.nameID == 3: record.string = f"KitGrotesk-{name}-{weight}-{track}"
        elif record.nameID == 6: record.string = f"KitGrotesk-{name}"
    font["OS/2"].usWeightClass = weight
    if "STAT" in font: del font["STAT"]
    font["head"].modified = font["head"].created
    font.recalcTimestamp = False
    target = Path(out) / f"{name}.ttf"
    font.save(target)
    print(target.name, target.stat().st_size)

if __name__ == "__main__":
    Path(sys.argv[2]).mkdir(parents=True, exist_ok=True)
    for name, weight, track in CUTS:
        cut(sys.argv[1], name, weight, track, sys.argv[2])
