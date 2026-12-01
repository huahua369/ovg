# OVG COLR test fixtures

Test assets only; no build dependency. The self-drawn outlines and generator are
adapted from VGUI's MIT `sample/res/fonts/ovg-color-glyph-fixture/regenerate.py`
(Copyright (c) 2026 hua); see [LICENSE.txt](LICENSE.txt). From any working
directory, run `python <path>/regenerate.py` with FontTools **4.61.1** on
`PYTHONPATH`; add `--check` to verify all eleven fonts and the positive byte include
without writing. The generator is standalone, with paths relative to itself.
Only `OvgColrFixture.ttf` is embedded in `ovg/ovg_colr_fixture_bytes.inc`.
Its SHA-256 is `486faaa66249dd744380fc86c5fd8f4929c514bb6d689cc393f0ba0d7c59bbbe`.

## Offline expectations

All TrueType files have the same family (`OVG COLR Fixture`, full name `OVG COLR Fixture
Regular`), static TrueType face 0, 1000 UPEM, CPAL palette 0, and glyph order.
Identity is the file's bytes, not its family. GIDs 0–8 are `.notdef`, `A`,
`emojiGradient`, `emojiLayers`, `emojiEmpty`, `colorBox`, `v0Accent`, `v1Accent`,
`emptyAccent`. The cmap is U+0041 → 1 (ordinary `A`), U+1F600 → 2 (ordinary
outline retained from O1), U+1F603 → 3 (COLRv0), U+1F604 → 4 (COLRv1, empty
base outline). All four retain their O1 metrics: advances 600/1000/1000/1000,
LSBs 100/100/100/0.

Coordinates are Y-up font units; colors below are packed `0xAABBGGRR`, not raw
HarfBuzz `hb_color_t`. All colors come from the palette, not the foreground.

- In the original seven fonts, GID 3 has no root ClipBox. Its two ordered fills are GID 5 red (`0xff0000ff`),
  then GID 6 blue (`0xffff0000`), both with identity transform. GID 5 is the
  rectangle `(100,0)`–`(900,700)`; GID 6 is `(300,200)`–`(700,500)`.
- In `OvgColrFixture.ttf`, GID 4 has root ClipBox `(0,-100,1000,800)` at identity. It starts with opaque
  red GID 5 at identity. Its second layer is GID 7 with PAD linear paint. The
  outer translation `(33,44)` wraps `(11,22)`: both the outline clip and the
  paint have cumulative `(44,66)`, i.e. `(1,0,0,1,44,66)` before Y inversion.
  The local gradient anchors are `(200,200) / (800,200) / (500,500)` and
  its ordered stops are `0:0xff000000` (opaque black), `0.5:0xffc04080`
  (opaque CPAL sRGB bytes R=128, G=64, B=192), and `1:0x80ffffff` (white, alpha 128).
  In root space the anchors are `(244,266) / (844,266) / (544,566)`. For a
  point `(x,y)` in local space, the unclamped gradient parameter is `(x−y)/600`.
- GID 7 has a clockwise outer contour: move `(380,200)`; quadratic via
  `(340,330)` to `(380,460)`; line to `(650,460)`; quadratic via `(690,330)`
  to `(650,200)`; close. Its counterclockwise hole is `(475,300) → (555,300) →
  (555,375) → (475,375) → close`. A second clockwise contour is `(570,400) →
  (570,455) → (630,455) → (630,400) → close`; at `(600,420)` the winding is
  −2, so non-zero fill covers the overlap and even-odd leaves it empty.
  The control-point box is `(340,200,690,460)` locally, `(384,266,734,526)` in
  root space; both endpoints and control points are inside the positive ClipBox.

Each negative preserves the same root ClipBox and first red fill. Only GID 4's
second layer changes:

| Font | Expected rejection (from the tables) |
| --- | --- |
| `stops33.ttf` | GID 7 PAD linear at identity with the positive anchors and 33 stops `i/32` (`i=0…32`), alternating opaque black and alpha-128 white, starting and ending black. |
| `composite.ttf` | `SRC_IN` composite, with green (`0xff00ff00`) GID 6 backdrop and blue (`0xffff0000`) GID 7 source, both at identity. |
| `wide.ttf` | Three shallow layer repetitions `16 × 16 × 10` of blue GID 7 at identity, for **2,561** total fills including the first red fill. HarfBuzz 14.3.1's paint walk delivers only **971**. |
| `collinear.ttf` | Same as the positive except third anchor `(500,200)`: cross product is zero. |
| `near-collinear.ttf` | Same as the positive except anchors `(200,200) / (30200,30199) / (30201,30200)`. The determinant is 1; its magnitude relative to the product of vector lengths is about `5.56e-10`, which fails the `1e-8` gradient guard, not the exact-zero test. |
| `outside-clip.ttf` | Same as the positive except outer translation `(433,44)`, cumulative `(444,66)`; GID 7's root-space control-point box `(784,266,1134,526)` exceeds `xMax=1000`. Actual rightmost ink reaches `x=1114`. |

The offline values above come from the generated `glyf`, `COLR`, and `CPAL`
tables, not from replaying callbacks. With HarfBuzz 14.3.1, the collector
sees the initial red fill before the divergent paint in all six negatives.

## O2.3 GPU pixel fixtures

The three `gpu-*.ttf` GID 4 graphs each contain just the GID 7 PAD gradient,
without the opaque red bottom layer. The root clip, two translations, outline,
and three anchors are the same as in the original gradient. Each has two
stops at offsets `0` and `1`:

| Font | Private `pixel_fixture` | Start (`0xAABBGGRR`) | End (`0xAABBGGRR`) | Midpoint over transparent RGBA8 |
| --- | --- | --- | --- | --- |
| `gpu-opaque.ttf` | `opaque` | `0xff000000` | `0xffffffff` | `(188,188,188,255)` |
| `gpu-alpha.ttf` | `alpha` | `0xff000000` | `0x80ffffff` | `(117,117,117,192)` |
| `gpu-transparent.ttf` | `transparent` | `0xff0000ff` | `0x00ff0000` | `(128,0,0,128)` |

For each gradient, the interior local point `(420,420)` maps to root
`(464,486)` and has `t=0`. The interior local point `(550,250)` maps to
root `(594,316)` and has `t=0.5`. The midpoint samples assume linear-light
premultiplied interpolation and sRGB-byte composition; the transparent
variant's midpoint over opaque green is approximately `(128,127,0,255)`.

None of these fonts is embedded or implicitly vector-eligible. The private
observer must supply the full exact bytes, shaped GID 4, and the matching
`ovg_colr_pixel_fixture` selector. Each profile has an independent one-layer
signature from the tables above. Only `gpu-transparent.ttf` also retains the
original GID 3 COLRv0 record, for same-face O1 bitmap/O2 vector mixing. Its
GID 3 keeps the original two-color signature and takes O1 even during the
private pixel test.

`gpu-cff-fallback.otf` is a static `OTTO` / `CFF ` face with family
`OVG COLR CFF Fallback` (1000 UPEM). U+1F604 shapes to GID 4, and its
COLRv0 ordered fills are opaque red GID 5 followed by opaque blue GID 6,
with no clip or translation. The red rectangle matches the TrueType layout.
The blue contour has a Type 2 cubic from `(300,200)` via `(260,300)` and
`(260,400)` to `(300,500)`, then lines to `(700,500)` and `(700,200)` and
back to the start. Use `(200,100)` for opaque red and `(500,350)` for opaque
blue, in root-space font units. GID 3 has the same COLRv0 layer pair as GID 4.
This is an O1 raster control; the private exact-byte path also rejects it
before O2 collection. No CFF/CFF2 vector support is implied.
