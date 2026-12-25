# SPDX-License-Identifier: GPL-3.0-or-later
"""Anycubic Kobra X spool holder: two white posts on the machine's top beam, each carrying a spool on either side
of it and a thin arm that rises above them to the tube guide.

Proportions are read off Anycubic's three-quarter product photo of the machine with four spools loaded. Three spools
is the printer with its fourth inlet fed by an ACE: the second post then carries one.
"""
from pathlib import Path

from .. import feeder, kit, spool
from ..kit import UnitDef

SPOOL_R = 0.25
# Each post carries a spool PAIR_HALF to either side; the posts stand further apart than a pair's spools, so the
# gap between the two pairs shows.
PAIR_HALF, POSTS = 0.125, (0.235, 0.815)
LANE_COUNTS = (3, 4)
BEAM_H, BEAM_D = 0.07, 0.16
SPOOL_Y = BEAM_D / 2 + 0.06
SPOOL_Z = BEAM_H + SPOOL_R + 0.09
# The bar the spools turn on reaches past the outer flange of each, ending in a cap.
AXLE_R, AXLE_HALF = 0.036, PAIR_HALF + 0.105
POST_HALF, STEM_HALF, POST_D = 0.045, 0.016, 0.05
GUIDE_Z = SPOOL_Z + SPOOL_R + 0.09
WHITE, SHADOW, METAL = "#e6e7e5", "#9b9d9c", "#c6c9cc"
_REPO = Path(__file__).resolve().parents[3]


def _box(sc, x0, x1, y0, y1, z0, z1, color):
    foot = [(x0, y0), (x0, y1), (x1, y1), (x1, y0)][::-1]
    sc.prism(foot, z0, z1, color, amb=0.82, dif=0.35, spec=0.1, power=16)
    sc.poly([(x, y, z1) for x, y in foot], kit.shift(color, 14))


def _centers(lanes):
    return [x + side * PAIR_HALF for x in POSTS for side in (-1, 1)][:lanes]


def draw_art(sc, colors, tier):
    detail = tier == "full"
    c = spool.spool_constants(_REPO)
    width = POSTS[1] + AXLE_HALF + 0.03
    sc.poly([(0.0, 0.0, 0), (width + 0.03, 0.0, 0), (width + 0.03, BEAM_D + 0.05, 0), (0, BEAM_D + 0.05, 0)], "#000", 0.45, blur=True)
    _box(sc, 0.03, width - 0.01, 0.0, BEAM_D, 0.0, BEAM_H, METAL)
    # Posts, bars and guides stand behind the spools, which overlap them.
    for x in POSTS:
        y0, y1 = SPOOL_Y + 0.02, SPOOL_Y + 0.02 + POST_D
        _box(sc, x - POST_HALF, x + POST_HALF, y0, y1, BEAM_H, SPOOL_Z + 0.05, WHITE)
        if detail:
            # The slot through each post.
            sc.poly(kit.rrect_front(x - 0.012, x + 0.012, BEAM_H + 0.035, BEAM_H + 0.13, 0.012, y0 - 0.001), SHADOW)
        _box(sc, x - STEM_HALF, x + STEM_HALF, y0, y1, SPOOL_Z + 0.05, GUIDE_Z, WHITE)
        _box(sc, x - 0.085, x + 0.085, y0, y1, GUIDE_Z, GUIDE_Z + 0.022, WHITE)
        if detail:
            for side in (-0.075, 0.075):
                _box(sc, x + side - 0.01, x + side + 0.01, y0 - 0.01, y0 + 0.01, GUIDE_Z - 0.02, GUIDE_Z, SHADOW)
        kit.roller(sc, x - AXLE_HALF, x + AXLE_HALF, SPOOL_Y, SPOOL_Z, AXLE_R, WHITE, WHITE, flange_k=1.35, solid=True)
    for lane, (xc, col) in enumerate(zip(_centers(len(colors)), colors)):
        spool.draw_spool(sc, (xc, SPOOL_Y, SPOOL_Z), SPOOL_R, col, c, lane, detail=detail)
    # Each bar comes out of the hub of the last spool on it and runs to its cap. With three spools the second
    # post's near half is bare, so that bar shows from the hub onwards.
    sc.layer = "front"
    half_width = c["spool_width"] * SPOOL_R / c["flange_radius"] / 2
    centers = _centers(len(colors))
    for x in POSTS:
        face = max(xc for xc in centers if abs(xc - x) <= PAIR_HALF + 1e-6) + half_width
        kit.roller(sc, face, x + AXLE_HALF, SPOOL_Y, SPOOL_Z, AXLE_R, WHITE, WHITE, flange_k=1.35, left_flange=False, solid=True)


_WHITE_RGB, _SHADOW_RGB = int(WHITE[1:], 16), int(SHADOW[1:], 16)
UNIT = UnitDef("kx_holder", 4, draw_art, feeder.tray_strip(_WHITE_RGB, _SHADOW_RGB), lane_variants=LANE_COUNTS)
# The four inlets merge inside the toolhead the spools feed.
UNIT.tray.combiner = "internal"
