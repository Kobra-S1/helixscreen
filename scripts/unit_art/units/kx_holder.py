# SPDX-License-Identifier: GPL-3.0-or-later
"""Anycubic Kobra X spool holder: two light grey posts on the machine's top beam, each carrying a bar with a spool
on either side, and a round stem rising above them to a guide bar with a tube fitting at each end.

Proportions are read off Anycubic's product photo and photos of the machine. Three spools is the printer with its
fourth inlet fed by an ACE: the second post then carries one,
and its other holder is drawn as the see-through echo of the spool that feeds that inlet.
"""
import math
from pathlib import Path

from .. import feeder, kit, spool
from ..kit import UnitDef

SPOOL_R = 0.25
# Each post carries a spool snug on either side. The right one stands further off, as the shared camera looks from the
# right and that spool would otherwise hide its post. The posts stand far enough apart for air between the pairs.
LEFT, RIGHT, POSTS = 0.16, 0.32, (0.29, 1.12)
LANE_COUNTS = (3, 4)
# The machine's top beam is wide and flat, and ends just past the posts: the outer spools overhang it.
BEAM_H, BEAM_D, BEAM_PAST = 0.075, 0.28, 0.13
# The posts stand on the middle of the beam.
SPOOL_Y = BEAM_D / 2 - 0.02
SPOOL_Z = BEAM_H + SPOOL_R + 0.09
# The bar the spools turn on ends in a cap just past the spool's hub.
AXLE_R, CAP_PAST = 0.036, 0.022
POST_HALF, STEM_R, POST_D = 0.045, 0.019, 0.05
# The guide bar reaches over both spools of its post.
GUIDE_HALF, GUIDE_H = 0.15, 0.036
GUIDE_Z = SPOOL_Z + SPOOL_R + 0.09
# The arm leans from the post's front face toward the viewer, the guide bar standing this far ahead of it.
LEAN = 0.11
# The holder of the inlet an ACE feeds takes no spool: it is drawn see-through, with an echo of the spool loaded from
# the ACE, grey while there is none.
GHOST, GHOST_SPOOL = 0.45, "#8f9193"
PLASTIC, SHADOW, METAL, FITTING, TUBE = "#d3d4d6", "#8f9193", "#bfc2c6", "#a9adb2", "#f4f5f4"
_REPO = Path(__file__).resolve().parents[3]


def _box(sc, x0, x1, y0, y1, z0, z1, color):
    foot = [(x0, y0), (x0, y1), (x1, y1), (x1, y0)][::-1]
    sc.prism(foot, z0, z1, color, amb=0.82, dif=0.35, spec=0.1, power=16)
    sc.poly([(x, y, z1) for x, y in foot], kit.shift(color, 14))


def _bar(sc, x0, x1, capped=False):
    kit.roller(sc, x0, x1, SPOOL_Y, SPOOL_Z, AXLE_R, PLASTIC, PLASTIC, flange_k=1.35, left_flange=False, right_flange=capped, solid=True)


def _post(sc, x, detail):
    y0 = SPOOL_Y + 0.02
    _box(sc, x - POST_HALF, x + POST_HALF, y0, y0 + POST_D, BEAM_H, SPOOL_Z + 0.05, PLASTIC)
    if detail:
        # The slot through each post.
        sc.poly(kit.rrect_front(x - 0.012, x + 0.012, BEAM_H + 0.035, BEAM_H + 0.13, 0.012, y0 - 0.001), SHADOW)


def _fitting(sc, x, y, z, detail):
    """A push fitting out of the guide bar's front face at y, angled up and forward, its tube leaving the same way."""
    def at(t):
        return (x, y - 0.83 * t, z + 0.56 * t)

    def ring(t, r):
        # A circle across the fitting's axis.
        _, cy, cz = at(t)
        turns = (2 * math.pi * i / 16 for i in range(16))
        return [(x + r * math.cos(a), cy + 0.56 * r * math.sin(a), cz + 0.83 * r * math.sin(a)) for a in turns]

    for k in range(9):
        sc.poly(ring(0.005 * k, 0.019), FITTING)
    sc.poly(ring(0.043, 0.015), TUBE)
    if detail:
        sc.line([at(0.043), at(0.085), (x, y - 0.1, z + 0.05)], TUBE, 0.015)


def _arm(sc, x, detail):
    """The round stem, leaning forward from the post, and the guide bar with its two fittings."""
    foot_y, top_y = SPOOL_Y + 0.02, SPOOL_Y + 0.02 - LEAN

    def ring(y, z):
        turns = (2 * math.pi * i / 14 for i in range(14))
        return [(x + STEM_R * math.cos(a), y + STEM_R * math.sin(a), z) for a in turns]

    low, high = ring(foot_y, SPOOL_Z), ring(top_y, GUIDE_Z)
    for i in range(14):
        a = 2 * math.pi * (i + 0.5) / 14
        normal = (math.cos(a), math.sin(a), 0.0)
        if kit.dot(normal, sc.camera.view) > -0.05:
            color = kit.shade(sc.camera, PLASTIC, normal, amb=0.72, dif=0.5, spec=0.25)
            sc.poly([low[i], low[(i + 1) % 14], high[(i + 1) % 14], high[i]], color)
    _box(sc, x - GUIDE_HALF, x + GUIDE_HALF, top_y - POST_D / 2, top_y + POST_D / 2, GUIDE_Z, GUIDE_Z + GUIDE_H, PLASTIC)
    for side in (-1, 1):
        _fitting(sc, x + side * (GUIDE_HALF - 0.026), top_y - POST_D / 2, GUIDE_Z + GUIDE_H / 2, detail)


def _centers(lanes):
    return [x + side for x in POSTS for side in (-LEFT, RIGHT)][:lanes]


def _unused_holder(sc, x, half_width, c, detail):
    """The right-hand holder of a post whose inlet an ACE feeds, see-through."""
    with sc.echo(GHOST):
        # From the post's face, which the echo, laid over the front layer, must not cover.
        _bar(sc, x + POST_HALF, x + RIGHT - half_width)
        spool.draw_spool(sc, (x + RIGHT, SPOOL_Y, SPOOL_Z), SPOOL_R, GHOST_SPOOL, c, kit.ECHO, detail=detail)
        _bar(sc, x + RIGHT + half_width, x + RIGHT + half_width + CAP_PAST, capped=True)


def draw_art(sc, colors, tier):
    detail = tier == "full"
    c = spool.spool_constants(_REPO)
    half_width = c["spool_width"] * SPOOL_R / c["flange_radius"] / 2
    centers = _centers(len(colors))
    # Which posts carry a spool on their right: all of them with four spools, the first only with three.
    full = [x + RIGHT in centers for x in POSTS]
    reach = [RIGHT + half_width + CAP_PAST if spool_there else 0.0 for spool_there in full]
    x0, x1 = POSTS[0] - BEAM_PAST, POSTS[1] + BEAM_PAST
    sc.poly([(x0 - 0.03, 0.0, 0), (x1 + 0.04, 0.0, 0), (x1 + 0.04, BEAM_D + 0.05, 0), (x0 - 0.03, BEAM_D + 0.05, 0)], "#000", 0.45, blur=True)
    _box(sc, x0, x1, 0.0, BEAM_D, 0.0, BEAM_H, METAL)
    # Posts and bars stand behind the spools, which overlap them.
    for x, right, spool_there in zip(POSTS, reach, full):
        # The bar goes through the post: draw it first, so the post covers its middle.
        kit.roller(sc, x - LEFT - half_width, x + right, SPOOL_Y, SPOOL_Z, AXLE_R, PLASTIC, PLASTIC, flange_k=1.35, left_flange=False, right_flange=spool_there, solid=True)
        _post(sc, x, detail)
    for lane, (xc, col) in enumerate(zip(centers, colors)):
        spool.draw_spool(sc, (xc, SPOOL_Y, SPOOL_Z), SPOOL_R, col, c, lane, detail=detail)
    # In front of the spools: each bar runs from the left spool's hub into the post, and the post stands before it.
    # A right spool's bar comes out of its hub again to the cap.
    sc.layer = "front"
    for x, right, spool_there in zip(POSTS, reach, full):
        if not spool_there:
            _unused_holder(sc, x, half_width, c, detail)
        _bar(sc, x - LEFT + half_width, x - POST_HALF * 0.5)
        _post(sc, x, detail)
        _arm(sc, x, detail)
        if spool_there:
            _bar(sc, x + RIGHT + half_width, x + right, capped=True)


_BODY_RGB, _SHADOW_RGB = int(PLASTIC[1:], 16), int(SHADOW[1:], 16)
UNIT = UnitDef("kx_holder", 4, draw_art, feeder.tray_strip(_BODY_RGB, _SHADOW_RGB), lane_variants=LANE_COUNTS)
# The four inlets merge inside the toolhead the spools feed.
UNIT.tray.combiner = "internal"
