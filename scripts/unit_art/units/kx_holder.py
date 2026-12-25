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
# Each post carries a spool snug on either side. The right one stands further off, as the shared camera looks from the
# right and that spool would otherwise hide its post. The posts stand far enough apart for air between the pairs.
LEFT, RIGHT, POSTS = 0.16, 0.255, (0.29, 1.09)
LANE_COUNTS = (3, 4)
BEAM_H, BEAM_D = 0.07, 0.16
SPOOL_Y = BEAM_D / 2 + 0.06
SPOOL_Z = BEAM_H + SPOOL_R + 0.09
# The bar the spools turn on ends in a cap just past the spool's hub; the side without a spool stops shorter.
AXLE_R, CAP_PAST, BARE = 0.036, 0.022, 0.27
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


def _bar(sc, x0, x1, capped=False):
    kit.roller(sc, x0, x1, SPOOL_Y, SPOOL_Z, AXLE_R, PLASTIC, PLASTIC, flange_k=1.35, left_flange=False, right_flange=capped, solid=True)


def _fitting(sc, x, y, z, detail):
    """A push fitting standing forward out of the guide bar's face at y, with the tube leaving it toward the viewer."""
    def ring(yy, r):
        return [(x + r * math.cos(2 * math.pi * i / 16), yy, z + r * math.sin(2 * math.pi * i / 16)) for i in range(16)]

    for k in range(9):
        sc.poly(ring(y - 0.004 * k, 0.019), FITTING)
    sc.poly(ring(y - 0.034, 0.015), TUBE)
    if detail:
        sc.line([(x, y - 0.034, z), (x, y - 0.075, z + 0.004), (x, y - 0.11, z + 0.02)], TUBE, 0.015)


def _post(sc, x, detail):
    y0 = SPOOL_Y + 0.02
    _box(sc, x - POST_HALF, x + POST_HALF, y0, y0 + POST_D, BEAM_H, SPOOL_Z + 0.05, PLASTIC)
    if detail:
        # The slot through each post.
        sc.poly(kit.rrect_front(x - 0.012, x + 0.012, BEAM_H + 0.035, BEAM_H + 0.13, 0.012, y0 - 0.001), SHADOW)


def _centers(lanes):
    return [x + side for x in POSTS for side in (-LEFT, RIGHT)][:lanes]


def draw_art(sc, colors, tier):
    detail = tier == "full"
    c = spool.spool_constants(_REPO)
    half_width = c["spool_width"] * SPOOL_R / c["flange_radius"] / 2
    centers = _centers(len(colors))
    # Which posts carry a spool on their right: all of them with four spools, the first only with three.
    full = [x + RIGHT in centers for x in POSTS]
    reach = [RIGHT + half_width + CAP_PAST if spool_there else BARE for spool_there in full]
    width = POSTS[1] + RIGHT + half_width + CAP_PAST + 0.04
    sc.poly([(0.0, 0.0, 0), (width + 0.03, 0.0, 0), (width + 0.03, BEAM_D + 0.05, 0), (0, BEAM_D + 0.05, 0)], "#000", 0.45, blur=True)
    _box(sc, 0.03, width - 0.01, 0.0, BEAM_D, 0.0, BEAM_H, METAL)
    # Posts, bars and guides stand behind the spools, which overlap them.
    for x, right in zip(POSTS, reach):
        y0, y1 = SPOOL_Y + 0.02, SPOOL_Y + 0.02 + POST_D
        # The bar goes through the post: draw it first, so the post covers its middle.
        kit.roller(sc, x - LEFT - half_width, x + right, SPOOL_Y, SPOOL_Z, AXLE_R, PLASTIC, PLASTIC, flange_k=1.35, left_flange=False, right_flange=True, solid=True)
        _post(sc, x, detail)
        ym = (y0 + y1) / 2
        _rod(sc, x, ym, SPOOL_Z + 0.05, GUIDE_Z, STEM_R, PLASTIC)
        _box(sc, x - GUIDE_HALF, x + GUIDE_HALF, y0, y1, GUIDE_Z, GUIDE_Z + GUIDE_H, PLASTIC)
        for side in (-1, 1):
            _fitting(sc, x + side * (GUIDE_HALF - 0.026), y0, GUIDE_Z + GUIDE_H / 2, detail)
    for lane, (xc, col) in enumerate(zip(centers, colors)):
        spool.draw_spool(sc, (xc, SPOOL_Y, SPOOL_Z), SPOOL_R, col, c, lane, detail=detail)
    # In front of the spools: each bar runs from the left spool's hub into the post, and the post stands before it.
    # A right spool's bar comes out of its hub again to the cap.
    sc.layer = "front"
    for x, right, spool_there in zip(POSTS, reach, full):
        _bar(sc, x - LEFT + half_width, x - POST_HALF * 0.5)
        _post(sc, x, detail)
        if spool_there:
            _bar(sc, x + RIGHT + half_width, x + right, capped=True)


_BODY_RGB, _SHADOW_RGB = int(PLASTIC[1:], 16), int(SHADOW[1:], 16)
UNIT = UnitDef("kx_holder", 4, draw_art, feeder.tray_strip(_BODY_RGB, _SHADOW_RGB), lane_variants=LANE_COUNTS)
# The four inlets merge inside the toolhead the spools feed.
UNIT.tray.combiner = "internal"
