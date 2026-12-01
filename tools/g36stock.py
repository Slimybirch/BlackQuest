# The G36C's folding skeleton stock, out (user 2026-12-01: the game's held G36C has none; traced off the user's
# side-on photo of a G36C, the right side, 2560 x 1805, the gun 2338 px long for its real 72 cm: 0.308 mm a px).
# Its parts as the photo shows them: the top arm off the hinge to the butt, the front section with its small
# rounded window and the release latch, the large open frame behind it, the thin lower arm thickening into the toe's
# curved web, the angled brace and the sling hole's boss at the butt, the tall butt plate. At that scale its front is
# 6.5 cm tall, the game's receiver's back 6.7 (z -0.113, y 0.024..0.091, 4.2 cm wide; the gun dump
# gun_ASR_6856): its front's top on the receiver's top. Photo px are of the crop from (1600, 600).
from stocks import Mesh, norm, sub, cross, dot, box, area2, triangulate

S = 0.000308 * 0.875     # metres a photo px, then 12.5% smaller (user 2026-12-01)
Z0, PX0 = -0.113, 105    # the receiver's back: the hinge's px
Y0, PY0 = 0.091, 88      # the stock's top at the hinge

def p(px, py): return (Z0 - (px - PX0) * S, Y0 - (py - PY0) * S)

def bridged(outer, holes):
    """one polygon of an outline and its holes: each hole joined by a slit up to the outline's top above it"""
    poly = list(outer)
    s_out = 1 if area2(poly) > 0 else -1
    for h in holes:
        h = list(h)
        if (1 if area2(h) > 0 else -1) == s_out: h.reverse()
        k = min(range(len(h)), key=lambda i: h[i][1])  # its topmost point
        hx, hy = h[k]
        # the outline's edge straight above it (smaller y), nearest
        best = None
        for i in range(len(poly)):
            a, b = poly[i], poly[(i + 1) % len(poly)]
            if (a[0] - hx) * (b[0] - hx) > 0 or a[0] == b[0]: continue
            y = a[1] + (b[1] - a[1]) * (hx - a[0]) / (b[0] - a[0])
            if y < hy and (best is None or y > best[1]): best = (i, y)
        i, y = best
        top = (hx, y)
        loop = h[k:] + h[:k] + [h[k]]
        poly = poly[:i + 1] + [top] + loop + [top] + poly[i + 1:]
    return poly

def extrude(m, outer, w, holes=()):
    """a side profile in photo px (with holes) extruded across x, half width w: its sides and the rims round the
    outline and each hole"""
    face = bridged(outer, holes)
    zy = [p(*q) for q in face]
    for side in (-1, 1):
        P = [(side * w, y, z) for z, y in zy]
        for a, b, c in triangulate(zy):
            n = norm(cross(sub(P[b], P[a]), sub(P[c], P[a])))
            if dot(n, (side, 0, 0)) <= 0: n = (side, 0.0, 0.0)
            m.t.append(tuple(m.add(P[i], n) for i in (a, b, c)))
    for loop, inside in [(outer, False)] + [(h, True) for h in holes]:
        q2 = [p(*q) for q in loop]
        ccw = area2(q2) > 0
        for i in range(len(q2)):
            (za, ya), (zb, yb) = q2[i], q2[(i + 1) % len(q2)]
            if abs(za - zb) + abs(ya - yb) < 1e-7: continue
            q = [(w, ya, za), (-w, ya, za), (-w, yb, zb), (w, yb, zb)]
            n = norm(cross(sub(q[1], q[0]), sub(q[3], q[0])))
            ez, ey = zb - za, yb - ya
            out = (0, -ez, ey) if ccw else (0, ez, -ey)
            if inside: out = tuple(-v for v in out)  # a hole's wall faces into the hole
            if dot(n, out) < 0: n = tuple(-v for v in n)
            e = [m.add(v, n) for v in q]
            m.t += [(e[0], e[1], e[2]), (e[0], e[2], e[3])]

def rounded(x0, x1, y0, y1, r, n=4):
    import math
    pts = []
    for cx, cy, a0 in ((x1 - r, y0 + r, -90), (x1 - r, y1 - r, 0), (x0 + r, y1 - r, 90), (x0 + r, y0 + r, 180)):
        for i in range(n + 1):
            a = math.radians(a0 + 90 * i / n)
            pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    return pts

def circle(cx, cy, r, n=10):
    import math
    return [(cx + r * math.cos(2 * math.pi * k / n), cy + r * math.sin(2 * math.pi * k / n)) for k in range(n)]

def stock():
    m = Mesh()
    # the frame: its top arm off the hinge, the butt plate's front, the toe's web and the lower arm back to the hinge
    outer = [(105, 88), (140, 93), (175, 100), (210, 108), (260, 115), (330, 121), (400, 124), (560, 125), (700, 122),
             (772, 118), (772, 577), (755, 575), (745, 555), (735, 515), (718, 470), (695, 430), (665, 398),
             (625, 370), (580, 350), (520, 332), (450, 316), (390, 303), (300, 299), (200, 300), (150, 302),
             (105, 302)]
    # the front section's small rounded window, the large open frame (its back the angled brace, its bottom the lower
    # arm's top), the sling hole through the boss at the butt
    small = rounded(192, 355, 165, 258, 12)
    big = [(392, 142), (733, 142), (724, 190), (714, 240), (704, 288), (690, 310), (640, 316), (580, 307), (500, 295),
           (440, 289), (392, 286)]
    sling = circle(707, 328, 8)
    extrude(m, outer, 0.0125, [small, big, sling])
    # the release latch on the front section's side (raised, ridged)
    for side in (-1, 1):
        x0, x1 = (0.0125, 0.0165) if side > 0 else (-0.0165, -0.0125)
        za, ya = p(160, 245)
        zb, yb = p(122, 168)
        box(m, x0, x1, ya, yb, za, zb)
    # the butt plate, wider, its back face rounded at the heel and the toe
    pad = [(772, 118), (800, 116), (828, 122), (843, 140), (849, 200), (853, 400), (858, 530), (856, 555), (845, 570),
           (815, 577), (772, 578)]
    extrude(m, pad, 0.019)
    return m
