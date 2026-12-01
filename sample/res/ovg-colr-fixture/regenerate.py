#!/usr/bin/env python3
# Copyright (c) 2026 hua; SPDX-License-Identifier: MIT
# Adapted from VGUI's sample/res/fonts/ovg-color-glyph-fixture/regenerate.py.
"""Build or verify the self-drawn OVG COLR fixtures (FontTools 4.61.1)."""

import argparse
import hashlib
import io
from pathlib import Path

import fontTools
from fontTools.fontBuilder import FontBuilder
from fontTools.pens.t2CharStringPen import T2CharStringPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib.tables.otTables import CompositeMode, ExtendMode, PaintFormat


HERE = Path(__file__).resolve().parent
EMBEDDED = HERE.parents[2] / "ovg" / "ovg_colr_fixture_bytes.inc"
PRIMARY = "OvgColrFixture.ttf"
FONTTOOLS_VERSION = "4.61.1"
FAMILY = "OVG COLR Fixture"
COPYRIGHT = "Copyright (c) 2026 hua"
TIMESTAMP = 3_785_529_600  # 2023-12-16 00:00:00 UTC, seconds since 1904-01-01.
UPEM = 1000
INK = (100, 0, 900, 700)
ROOT_CLIP = (0, -100, 1000, 800)
A_CONTOURS = (((100, 0), (325, 700), (675, 700), (900, 0), (700, 0),
               (650, 160), (350, 160), (300, 0)),
              ((407, 340), (593, 340), (535, 525), (465, 525)))
CMAP = {0x41: "A", 0x1F600: "emojiGradient", 0x1F603: "emojiLayers", 0x1F604: "emojiEmpty"}
RED, BLUE, GREEN, BLACK, WHITE, MID = range(6)
PALETTE = [(1, 0, 0, 1), (0, 0, 1, 1), (0, 1, 0, 1), (0, 0, 0, 1), (1, 1, 1, 1),
           (128 / 255, 64 / 255, 192 / 255, 1)]
SOLID_LAYERS = [("colorBox", RED), ("v0Accent", BLUE)]


def polygon(pen, first, *rest):
    pen.moveTo(first)
    for point in rest:
        pen.lineTo(point)
    pen.closePath()


def outline(*contours):
    pen = TTGlyphPen(None)
    for contour in contours:
        polygon(pen, *contour)
    return pen.glyph()


def box_contour(x0, y0, x1, y1):
    return ((x0, y0), (x0, y1), (x1, y1), (x1, y0))


def rectangle(x0, y0, x1, y1):
    return outline(box_contour(x0, y0, x1, y1))


def curved_accent():
    pen = TTGlyphPen(None)
    # Clockwise outer contour with two explicit off-curve controls.
    pen.moveTo((380, 200))
    pen.qCurveTo((340, 330), (380, 460))
    pen.lineTo((650, 460))
    pen.qCurveTo((690, 330), (650, 200))
    pen.closePath()
    # Counterclockwise inner contour keeps the hole under non-zero fill.
    polygon(pen, (475, 300), (555, 300), (555, 375), (475, 375))
    # A second clockwise contour inside the outer one, away from the hole.
    # (600, 420) has winding magnitude two: filled by non-zero, not even-odd.
    polygon(pen, (570, 400), (570, 455), (630, 455), (630, 400))
    return pen.glyph()


def solid(index):
    return {"Format": PaintFormat.PaintSolid, "PaletteIndex": index, "Alpha": 1.0}


def paint_glyph(glyph, fill):
    return {"Format": PaintFormat.PaintGlyph, "Glyph": glyph, "Paint": fill}


def layers(*paints):
    return {"Format": PaintFormat.PaintColrLayers, "Layers": paints}


def translate(paint, dx, dy):
    return {"Format": PaintFormat.PaintTranslate, "Paint": paint, "dx": dx, "dy": dy}


ANCHORS = (200, 200, 800, 200, 500, 500)


def linear(count=3, anchors=ANCHORS, stops=None):
    if stops is None:
        if count == 3:
            stops = [(0.0, BLACK, 1.0), (0.5, MID, 1.0), (1.0, WHITE, 0.5)]
        else:
            stops = [(i / (count - 1), WHITE if i % 2 else BLACK, 0.5 if i % 2 else 1.0)
                     for i in range(count)]
    return {
        "Format": PaintFormat.PaintLinearGradient,
        "ColorLine": {
            "Extend": ExtendMode.PAD,
            "ColorStop": [{"StopOffset": offset, "PaletteIndex": index, "Alpha": alpha}
                          for offset, index, alpha in stops],
        },
        **dict(zip(("x0", "y0", "x1", "y1", "x2", "y2"), anchors)),
    }


def translated_gradient(dx=33, anchors=ANCHORS, stops=None):
    gradient = paint_glyph("v1Accent", linear(anchors=anchors, stops=stops))
    return translate(translate(gradient, 11, 22), dx, 44)


def variants():
    yield PRIMARY, translated_gradient()
    yield "stops33.ttf", paint_glyph("v1Accent", linear(count=33))
    yield "composite.ttf", {
        "Format": PaintFormat.PaintComposite,
        "CompositeMode": CompositeMode.SRC_IN,
        "SourcePaint": paint_glyph("v1Accent", solid(BLUE)),
        "BackdropPaint": paint_glyph("v0Accent", solid(GREEN)),
    }
    # Reused subgraphs keep the table small; expanded, this second layer has
    # 2,560 fills, enough to exhaust HarfBuzz's edge budget despite shallow depth.
    wide = paint_glyph("v1Accent", solid(BLUE))
    for factor in (10, 16, 16):
        wide = layers(*[wide] * factor)
    yield "wide.ttf", wide
    yield "collinear.ttf", translated_gradient(anchors=(200, 200, 800, 200, 500, 200))
    # Integer anchors: u=(30000,29999), v=(30001,30000), det=1 but
    # |det|/(|u||v|) is about 5.56e-10 (below the collector's 1e-8 guard).
    yield "near-collinear.ttf", translated_gradient(anchors=(200, 200, 30200, 30199, 30201, 30200))
    yield "outside-clip.ttf", translated_gradient(dx=433)


def base_font(glyph_order, *, is_ttf=True):
    fb = FontBuilder(UPEM, isTTF=is_ttf)
    fb.font["head"].created = fb.font["head"].modified = TIMESTAMP
    fb.setupGlyphOrder(list(glyph_order))
    fb.setupCharacterMap(CMAP)
    return fb


def setup_common(fb, metrics, family=FAMILY, ps_name="OVGCOLRFixture-Regular"):
    fb.setupHorizontalMetrics(metrics)
    fb.setupHorizontalHeader(ascent=800, descent=-200)
    fb.setupNameTable({
        "copyright": COPYRIGHT,
        "familyName": family,
        "styleName": "Regular",
        "uniqueFontIdentifier": ps_name + ";1.000",
        "fullName": family + " Regular",
        "psName": ps_name,
        "version": "Version 1.000",
        "licenseDescription": "MIT License; see the accompanying LICENSE.txt.",
    })
    fb.setupOS2(version=4, fsSelection=0xC0, sTypoAscender=800, sTypoDescender=-200,
                sTypoLineGap=0, usWinAscent=800, usWinDescent=200)
    fb.setupPost()
    fb.setupCPAL([PALETTE])


def build_tt(paint, *, include_v0=True, include_backdrop=True):
    glyphs = {
        ".notdef": outline(),
        "A": outline(*A_CONTOURS),
        "emojiGradient": rectangle(*INK),
        "emojiLayers": rectangle(*INK),
        "emojiEmpty": outline(),
        "colorBox": rectangle(*INK),
        "v0Accent": rectangle(300, 200, 700, 500),
        "v1Accent": curved_accent(),
        "emptyAccent": rectangle(550, 350, 800, 600),
    }
    fb = base_font(glyphs)
    fb.setupGlyf(glyphs)
    setup_common(fb, {
        name: (600 if name == "A" else 1000, glyph.xMin if glyph.numberOfContours else 0)
        for name, glyph in glyphs.items()
    })
    # Let FontTools select v1 without converting the legacy v0 record to v1.
    paints = {"emojiLayers": SOLID_LAYERS} if include_v0 else {}
    paints["emojiEmpty"] = layers(paint_glyph("colorBox", solid(RED)), paint) if include_backdrop else paint
    fb.setupCOLR(paints, clipBoxes={"emojiEmpty": ROOT_CLIP})
    return font_bytes(fb)


def build_cff():
    ink_contours = (box_contour(*INK),)
    contours = {
        ".notdef": (), "A": A_CONTOURS, "emojiGradient": ink_contours,
        "emojiLayers": ink_contours, "emojiEmpty": ink_contours,
        "colorBox": ink_contours, "v0Accent": (),
    }
    chars, metrics = {}, {}
    for name, outlines in contours.items():
        advance = 600 if name == "A" else 1000
        pen = T2CharStringPen(advance, None)
        for contour in outlines:
            polygon(pen, *contour)
        lsb = 100 if outlines else 0
        if name == "v0Accent":
            pen.moveTo((300, 200))
            pen.curveTo((260, 300), (260, 400), (300, 500))
            pen.lineTo((700, 500))
            pen.lineTo((700, 200))
            pen.closePath()
            lsb = 270  # leftmost point of the cubic, at t=1/2
        chars[name] = pen.getCharString()
        metrics[name] = (advance, lsb)
    family, ps_name = "OVG COLR CFF Fallback", "OVGCOLRCFFFallback-Regular"
    fb = base_font(chars, is_ttf=False)
    fb.setupCFF(ps_name, {"FullName": family + " Regular", "FamilyName": family, "Weight": "Regular"},
                chars, {})
    setup_common(fb, metrics, family, ps_name)
    fb.setupCOLR({"emojiLayers": SOLID_LAYERS, "emojiEmpty": SOLID_LAYERS})
    return font_bytes(fb)


def font_bytes(fb):
    with io.BytesIO() as result:
        fb.save(result)
        return result.getvalue()


def fonts():
    for name, extra in variants():
        yield name, build_tt(extra)
    for name, start, end, end_alpha, include_v0 in (
        ("gpu-opaque.ttf", BLACK, WHITE, 1.0, False),
        ("gpu-alpha.ttf", BLACK, WHITE, 0.5, False),
        ("gpu-transparent.ttf", RED, BLUE, 0.0, True),
    ):
        paint = translated_gradient(stops=[(0.0, start, 1.0), (1.0, end, end_alpha)])
        yield name, build_tt(paint, include_v0=include_v0, include_backdrop=False)
    yield "gpu-cff-fallback.otf", build_cff()


def byte_include(data):
    return "".join(
        "    " + ", ".join(f"0x{byte:02x}" for byte in data[start:start + 12]) + ",\n"
        for start in range(0, len(data), 12)
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="verify outputs without writing them")
    args = parser.parse_args()
    if fontTools.__version__ != FONTTOOLS_VERSION:
        raise SystemExit(f"Expected FontTools {FONTTOOLS_VERSION}; got {fontTools.__version__}")

    for name, data in fonts():
        path = HERE / name
        if args.check:
            if not path.is_file() or path.read_bytes() != data:
                raise SystemExit(f"Regeneration did not reproduce {path}")
        else:
            path.write_bytes(data)
        print(f"{name}: {len(data)} bytes, SHA-256 {hashlib.sha256(data).hexdigest()}")

        if name == PRIMARY:
            include = byte_include(data)
            if args.check:
                if not EMBEDDED.is_file() or EMBEDDED.read_text(encoding="ascii") != include:
                    raise SystemExit(f"Regeneration did not reproduce {EMBEDDED}")
            else:
                EMBEDDED.write_bytes(include.encode("ascii"))


if __name__ == "__main__":
    main()
