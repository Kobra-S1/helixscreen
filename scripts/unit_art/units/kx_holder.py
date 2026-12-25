# SPDX-License-Identifier: GPL-3.0-or-later
"""Anycubic Kobra X spool holder: two light grey posts on the machine's top beam, each carrying a bar with a spool
on either side, and a round stem rising above them to a guide bar with a tube fitting at each end.

Proportions are read off Anycubic's product photo and photos of the machine. Three spools is the printer with its
fourth inlet fed by an ACE: the second post then carries one.
"""
import math
from pathlib import Path

from .. import feeder, kit, spool
from ..kit import UnitDef

SPOOL_R = 0.25
# Each post carries a spool PAIR_HALF to either side; the posts stand further apart than a pair's spools, so the
# gap between the two pairs shows.
PAIR_HALF, POSTS = 0.195, (0.3, 1.02)
LANE_COUNTS = (3, 4)
BEAM_H, BEAM_D = 0.07, 0.16
SPOOL_Y = BEAM_D / 2 + 0.06
SPOOL_Z = BEAM_H + SPOOL_R + 0.09
# The bar the spools turn on reaches past the outer flange of each, ending in a cap.
AXLE_R, AXLE_HALF = 0.036, PAIR_HALF + 0.095
POST_HALF, STEM_R, POST_D = 0.045, 0.019, 0.05
# The guide bar reaches over both spools of its post.
GUIDE_HALF, GUIDE_H = 0.15, 0.036
GUIDE_Z = SPOOL_Z + SPOOL_R + 0.09
PLASTIC, SHADOW, METAL, FITTING, TUBE = "#d3d4d6", "#8f9193", "#bfc2c6", "#a9adb2", "#f4f5f4"
_REPO = Path(__file__).resolve().parents[3]


def _box(sc, x0, x1, y0, y1, z0, z1, color):
    foot = [(x0, y0), (x0, y1), (x1, y1), (x1, y0)][::-1]
    sc.prism(foot, z0, z1, color, amb=0.82, dif=0.35, spec=0.1, power=16)
    sc.poly([(x, y, z1) for x, y in foot], kit.shift(color, 14))


def _rod(sc, x, y, z0, z1, r, color):
    foot = [(x + r * math.cos(2 * math.pi * i / 14), y + r * math.sin(2 * math.pi * i / 14)) for i in range(14)]
    sc.prism(foot, z0, z1, color, amb=0.72, dif=0.5, spec=0.25, power=16)


def _bar(sc, x0, x1, capped=True):
    kit.roller(sc, x0, x1, SPOOL_Y, SPOOL_Z, AXLE_R, PLASTIC, PLASTIC, flange_k=1.35, left_flange=False, right_flange=capped, solid=True)


def _post(sc, x, detail):
    y0 = SPOOL_Y + 0.02
    _box(sc, x - POST_HALF, x + POST_HALF, y0, y0 + POST_D, BEAM_H, SPOOL_Z + 0.05, PLASTIC)
    if detail:
        # The slot through each post.
        sc.poly(kit.rrect_front(x - 0.012, x + 0.012, BEAM_H + 0.035, BEAM_H + 0.13, 0.012, y0 - 0.001), SHADOW)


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
        kit.roller(sc, x - AXLE_HALF, x + AXLE_HALF, SPOOL_Y, SPOOL_Z, AXLE_R, PLASTIC, PLASTIC, flange_k=1.35, solid=True)
        _post(sc, x, detail)
        ym = (y0 + y1) / 2
        _rod(sc, x, ym, SPOOL_Z + 0.05, GUIDE_Z, STEM_R, PLASTIC)
        _box(sc, x - GUIDE_HALF, x + GUIDE_HALF, y0, y1, GUIDE_Z, GUIDE_Z + GUIDE_H, PLASTIC)
        for side in (-1, 1):
            # A push fitting in each end of the bar, the tube leaving it sideways.
            end = x + side * GUIDE_HALF
            z = GUIDE_Z + GUIDE_H / 2
            kit.roller(sc, *sorted((end, end + side * 0.022)), ym, z, 0.014, FITTING, FITTING, left_flange=False, right_flange=False, solid=True)
            if detail:
                sc.line([(end + side * 0.02, ym, z), (end + side * 0.05, ym, z + 0.012)], TUBE, 0.014)
    for lane, (xc, col) in enumerate(zip(_centers(len(colors)), colors)):
        spool.draw_spool(sc, (xc, SPOOL_Y, SPOOL_Z), SPOOL_R, col, c, lane, detail=detail)
    # In front of the spools, each bar leaves the hub of the last spool on it. Past a second spool that is its near
    # end. With three spools the second post's near side is bare: the post stands before that spool, so it is drawn
    # again over the spool and the bar, and the bare end comes out of its near face.
    sc.layer = "front"
    half_width = c["spool_width"] * SPOOL_R / c["flange_radius"] / 2
    centers = _centers(len(colors))
    for x in POSTS:
        on_post = [xc for xc in centers if abs(xc - x) <= PAIR_HALF + 1e-6]
        face = max(on_post) + half_width
        if len(on_post) == 2:
            _bar(sc, face, x + AXLE_HALF)
        else:
            _bar(sc, face, x, capped=False)
            _post(sc, x, detail)
            _bar(sc, x + POST_HALF, x + AXLE_HALF)


_BODY_RGB, _SHADOW_RGB = int(PLASTIC[1:], 16), int(SHADOW[1:], 16)
UNIT = UnitDef("kx_holder", 4, draw_art, feeder.tray_strip(_BODY_RGB, _SHADOW_RGB), lane_variants=LANE_COUNTS)
# The four inlets merge inside the toolhead the spools feed.
UNIT.tray.combiner = "internal"
