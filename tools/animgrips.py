# the off hand's grips from the game's own animations on the disc, no game run: animgrips.py <iso> <out.bin>
# [--check <learned.bin>]
# Each gun's .db (/levels/*/fpguns/bg1_<gun>.db) holds its skeleton (names, inverse bind matrices) and its clips (a
# node tree whose leaves point at packed streams). The streams are decoded as the game's FUN_000959A0 does (records
# of 18 kinds: per-frame keys raw or quantised, or polynomials over a segment; quaternions as 24-bit floats), a
# rotation and a position per tracked bone, the bones level by level through the skeleton (NOTES 2026-12-09). Every
# frame of every clip is posed; the grips are chosen as the game's own learning does (vr_gun.cpp LearnGrips): a
# magazine 2 cm or more out of the gun, a slide or handle 1.2 cm or more back, the frame the left palm is nearest it;
# the magnum's hammer at its largest turn. Written as vr_gun.cpp's grips file (16-byte key, RackGrip). Reference for
# the headset build's step (ondevice/game/java/.../GripExtractor.java), which does the same in Java.
import math, struct, sys

# ---------------------------------------------------------------- the disc
MAGIC = b"MICROSOFT*XBOX*MEDIA"
def disc_files(iso):
    f = open(iso, "rb")
    for part in (0, 0x18300000, 0xFD90000, 0x2080000):
        f.seek(part + 32 * 2048)
        if f.read(20) == MAGIC: base = part; break
    else: raise SystemExit("not an Xbox disc image")
    rs, rsz = struct.unpack("<II", f.read(8))
    def table(sec, size): f.seek(base + sec * 2048); return f.read(size)
    out = {}
    def walk(t, off, path):
        if off * 4 + 14 > len(t): return
        l, r, sec, size, attr, nl = struct.unpack_from("<HHIIBB", t, off * 4)
        if l == 0xFFFF: return
        name = t[off * 4 + 14: off * 4 + 14 + nl].decode("latin-1"); full = path + "/" + name
        if attr & 0x10:
            if size: walk(table(sec, size), 0, full)
        else: out[full.lower()] = (sec, size)
        for n in (l, r):
            if n: walk(t, n, path)
    walk(table(rs, rsz), 0, "")
    def read(path): sec, size = out[path]; f.seek(base + sec * 2048); return f.read(size)
    return out, read

# ---------------------------------------------------------------- the streams (FUN_00095850 sizes, FUN_000959A0 values)
def recsize(b, o):
    t = b[o]; n = b[o+1] | b[o+2] << 8
    fixed = {2: 0x10, 3: 0x1C, 4: 0x28, 5: 0x34, 9: 4, 10: 0x10, 11: 0x1C, 12: 0x28, 13: 0x34, 17: 4}
    if t in fixed: return fixed[t]
    if t == 0: return ((4*n + 3) & ~3) + 4
    if t in (6, 14): return ((12*n + 3) & ~3) + 4
    if t == 7: return ((3*(n + 9)) & ~3) + 4
    if t == 8: return ((6*n + 0x1B) & ~3) + 4
    if t == 15: return ((4*n + 0x1B) & ~3) + 4
    if t == 16: return ((8*n + 0x1B) & ~3) + 4
    if t == 1:
        p = o + 4
        for _ in range(n): p += recsize(b, p)
        return p - o
    raise ValueError("record kind %d at %x" % (t, o))
def f24x4(b, o):  # FUN_000957F0: four floats of 24 bits (their top 3 bytes) in 12
    return [struct.unpack('<f', bytes([0, b[o+3*i], b[o+3*i+1], b[o+3*i+2]]))[0] for i in range(4)]
def f3(b, o): return list(struct.unpack_from('<3f', b, o))
def lerp(a, c, f): return [x + (y - x) * f for x, y in zip(a, c)]
def nlerp(a, c, f):
    if sum(x * y for x, y in zip(a, c)) < 0: c = [-x for x in c]
    return lerp(a, c, f)
def horner(ps, t):  # the highest degree first, the constant last (FUN_00095750 a + b t)
    v = ps[0]
    for p in ps[1:]: v = [q + x * t for q, x in zip(p, v)]
    return v
def ev(b, o, t):
    typ = b[o]; n = b[o+1] | b[o+2] << 8; p = o + 4; nxt = o + recsize(b, o)
    i = int(math.floor(t)); f = t - i
    if typ == 0:
        k = struct.unpack_from('<%df' % n, b, p); v = k[i]
        return [v if f < 0.01 else v + (k[i+1] - v) * f], nxt
    if typ == 1:  # segments, each over its own count of frames (sharing their ends)
        q = p
        for c in range(n):
            cn = b[q+1] | b[q+2] << 8
            if t <= cn - 1 or c == n - 1: return ev(b, q, t)[0], nxt
            t -= cn - 1; q += recsize(b, q)
    if typ in (2, 3, 4, 5): ps = [f3(b, p + 12*k) for k in range(typ - 1)]; return horner(ps, t), nxt
    if typ == 6:
        a = f3(b, p + 12*i); return (a if f < 0.01 else lerp(a, f3(b, p + 12*(i+1)), f)), nxt
    if typ in (7, 8):
        base, scale = f3(b, p), f3(b, p + 12); q = p + 24
        def key(j):
            raw = [b[q+3*j+k] for k in range(3)] if typ == 7 else list(struct.unpack_from('<3H', b, q + 6*j))
            return [bb + s * r for bb, s, r in zip(base, scale, raw)]
        a = key(i); return (a if f < 0.01 else lerp(a, key(i+1), f)), nxt
    if typ == 9: return [0.0, 0.0, 0.0], nxt
    if typ in (10, 11, 12, 13): ps = [f24x4(b, p + 12*k) for k in range(typ - 9)]; return horner(ps, t), nxt
    if typ == 14:  # (the game's own stride: 16 a key to its first, 12 to its next)
        a = f24x4(b, p + 16*i); return (a if f < 0.01 else nlerp(a, f24x4(b, p + 16*i + 12), f)), nxt
    if typ in (15, 16):
        base, scale = f24x4(b, p), f24x4(b, p + 12); q = p + 24
        def key(j):
            raw = [b[q+4*j+k] for k in range(4)] if typ == 15 else list(struct.unpack_from('<4H', b, q + 8*j))
            return [bb + s * r for bb, s, r in zip(base, scale, raw)]
        a = key(i); return (a if f < 0.01 else nlerp(a, key(i+1), f)), nxt
    if typ == 17: return [0.0, 0.0, 0.0, 1.0], nxt
    raise ValueError(typ)
def norm(q): l = math.sqrt(sum(x * x for x in q)) or 1; return [x / l for x in q]
def pose(b, stream, n, t):  # FUN_000964C0: per track a rotation (x y z w) then a position
    out = []; o = stream
    for _ in range(n):
        q, o = ev(b, o, t); p, o = ev(b, o, t); out.append((norm(q), p))
    return out
def tracks_in(b, stream, end):  # records to the stream's end (then the '_' padding), two a track
    o = stream; n = 0
    while o < end and b[o] != 0x5F: o += recsize(b, o); n += 1
    return n // 2

# ---------------------------------------------------------------- 4x4, p' = M p
def mm(a, c): return [[sum(a[i][k] * c[k][j] for k in range(4)) for j in range(4)] for i in range(4)]
def inv(m):
    r = [[m[j][i] for j in range(3)] for i in range(3)]; t = [m[i][3] for i in range(3)]
    return [r[0] + [-sum(r[0][k] * t[k] for k in range(3))], r[1] + [-sum(r[1][k] * t[k] for k in range(3))],
            r[2] + [-sum(r[2][k] * t[k] for k in range(3))], [0, 0, 0, 1]]
def qmat(q, p):
    x, y, z, w = q
    return [[1-2*(y*y+z*z), 2*(x*y-z*w), 2*(x*z+y*w), p[0]], [2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w), p[1]],
            [2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y), p[2]], [0, 0, 0, 1]]
def apply(m, p): return [sum(m[i][k] * p[k] for k in range(3)) + m[i][3] for i in range(3)]
def turn(m): return math.acos(max(-1.0, min(1.0, (m[0][0] + m[1][1] + m[2][2] - 1) / 2)))

# ---------------------------------------------------------------- a gun's .db
def skeleton(b):
    i = b.find(b'World\0'); assert i > 0, 'no skeleton'
    # just before the names, their offsets from the skeleton's block, 24 apart: walked back to the first, the count
    nb = 0
    while struct.unpack_from('<I', b, i - 4 * (nb + 1))[0] + 24 * (nb + 1) == struct.unpack_from('<I', b, i - 4)[0] + 24:
        nb += 1
    base = i - struct.unpack_from('<I', b, i - 4 * nb)[0]  # (the first entry: the first name's offset)
    names = [b[i + 24*k: i + 24*k + 24].split(b'\0')[0].decode('latin-1') for k in range(nb)]
    # +0x70 the inverse bind matrices (row-vector 4x4)
    IB = []
    for k in range(nb):
        v = struct.unpack_from('<16f', b, base + 0x70 + 64*k)
        m = [[v[j*4+r] for j in range(4)] for r in range(3)]  # transposed into p' = M p
        IB.append(m + [[0, 0, 0, 1]])  # (stored with 0 there, not 1)
    return names, IB
def hierarchy(names):
    ix = {n: k for k, n in enumerate(names)}; par = [-1] * len(names)
    def p(c, q):
        if c in ix and q in ix: par[ix[c]] = ix[q]
    p('Extra', 'World'); p('Root', 'World')
    for s in ('lft', 'rt'):
        p('Shoulder_' + s, 'Root'); p('Elbow_' + s, 'Shoulder_' + s); p('Wrist_' + s, 'Elbow_' + s)
        for fn in ('Finger1', 'Finger2', 'Finger3', 'Finger4', 'Thumb'):
            p('%s_Top_%s' % (fn, s), 'Wrist_' + s); p('%s_Mid_%s' % (fn, s), '%s_Top_%s' % (fn, s))
            p('%s_Tip_%s' % (fn, s), '%s_Mid_%s' % (fn, s))
    p('Joint_wrist_twist', 'Elbow_lft')
    roots = [n for n in names if n.endswith('_Root') and n != 'Root']
    gun_root = roots[0] if roots else None
    if gun_root:
        p(gun_root, 'Wrist_rt')
        for k, n in enumerate(names):
            if par[k] == -1 and n != 'World' and n != gun_root: par[k] = ix[gun_root]
    return par, (ix[gun_root] if gun_root else -1)
def clips(b):
    first = b.find(b'FP_'); assert first > 0, 'no clips'
    base = first - struct.unpack_from('<I', b, first - 0x10)[0]
    n = struct.unpack_from('<I', b, base + 0x24)[0]; lst = base + struct.unpack_from('<I', b, base + 0x28)[0]
    # the data blocks (their list after the clips'): each ends where the next begins (the section's size the last's)
    nd = struct.unpack_from('<I', b, base + 0x2C)[0]; dl = base + struct.unpack_from('<I', b, base + 0x30)[0]
    starts = sorted(base + struct.unpack_from('<I', b, dl + 4*i)[0] for i in range(nd)) + [base + struct.unpack_from('<I', b, base)[0]]
    out = []
    for i in range(n):
        rec = base + struct.unpack_from('<I', b, lst + 4*i)[0]
        name = b[base + struct.unpack_from('<I', b, rec)[0]:].split(b'\0')[0].decode()
        def walk(node, depth=0):
            if depth > 16: return
            w = struct.unpack_from('<I', b, node)[0]
            if w & 0xFF == 0x16:
                blk = base + struct.unpack_from('<I', b, node + 0x10)[0]
                h = struct.unpack_from('<12I', b, blk)
                if h[7] == 4: out.append((name, blk + 0x30, h[5], next(e for e in starts if e > blk)))
            elif w & 0xFF in (2, 8):
                for c in range((w >> 8) & 0xFF): walk(base + struct.unpack_from('<I', b, node + 0x10 + 4*c)[0], depth + 1)
        walk(base + struct.unpack_from('<I', b, rec + 4)[0])
    seen = set(); uniq = []
    for c in out:
        if c[1] not in seen: seen.add(c[1]); uniq.append(c)
    return uniq
def map_tracks(b, names, IB, par, stream, n, tol=0.004):
    """track -> bone: level by level, a parent's children together in its track's order; which child, by the
    track's stored offset against the child's bind offset"""
    Bd = [inv(m) for m in IB]
    def off(k): L = mm(inv(Bd[par[k]]), Bd[k]); return [L[i][3] for i in range(3)]
    P = pose(b, stream, n, 0)
    kids = {k: [c for c in range(len(names)) if par[c] == k] for k in range(len(names))}
    order = [names.index('World')]; done = set(order); qi = 0; j = 1
    while j < n:
        while qi < len(order) and all(c in done for c in kids[order[qi]]): qi += 1
        if qi >= len(order): break
        cand = [c for c in kids[order[qi]] if c not in done]
        e, c = min((math.dist(off(x), P[j][1]), x) for x in cand)
        if e > tol:
            later = sorted((math.dist(off(x), P[j][1]), x) for q in order[qi+1:] for x in kids[q] if x not in done)
            if later and later[0][0] <= tol: done.update(cand); e, c = later[0]
        order.append(c); done.add(c); j += 1
    return order

# ---------------------------------------------------------------- the guns (vr_reload.cpp kParts, vr_gun.cpp RigOf)
# code: (magazine row, its middle, rack row or -1, its point; the left hand's rows; the gun's root row, hammer row)
LEFT = (18, 63)
GUNS = {
    'AK1': (81, (0, -0.054, 0.127), 84, (0.031, 0.065, 0.132), LEFT),
    'PST': (114, (0, -0.022, -0.057), 117, (0, 0.080, -0.094), LEFT),
    'GK1': (117, (0, -0.012, -0.047), 120, (0, 0.074, -0.090), LEFT),
    'ASR': (78, (0, -0.055, 0.075), 81, (0.025, 0.076, 0.100), LEFT),
    'M16': (78, (0, -0.010, 0.077), 84, (0, 0.110, -0.100), LEFT),
    'BNS': (78, (0, -0.012, 0.078), 84, (0, 0.110, -0.100), LEFT),
    'MP1': (78, (0, -0.032, 0.094), 84, (0.030, 0.097, 0.208), LEFT),
    'P90': (78, (0, 0.067, -0.164), 81, (0.025, 0.028, 0.102), LEFT),
    'SMG': (114, (0, -0.070, -0.028), 117, (0.029, 0.051, 0.029), (18, 60)),
    'SM3': (111, (0, -0.038, -0.025), 117, (0.0365, 0.0736, 0), LEFT),
    'SNR': (81, (0, -0.002, 0.092), 84, (0.025, 0.045, 0.120), LEFT),
    'HVY': (99, (0.025, 0.035, 0.128), 114, (0.035, 0.077, 0.082), (15, 60)),
    'MGN': (9, (0.001, 0.045, -0.0135), -1, (0, 0, 0), (39, 84)),
}
PALM = (0.117, -0.003, 0.204)  # kRig[0].palm (the mesh)

FIRE = ('_S_100', '_S_110', '_S_114', '_S_130', '_S_170', '_S_176')  # hooks.cpp IsFireClip
def grips_of(code, b, log):
    mag, mid, rack, rpt, (hand, hi) = GUNS[code]
    names, IB = skeleton(b); par, root = hierarchy(names)
    cl = clips(b)
    # the tracks a clip holds: the same in every clip of a gun; from those whose records end cleanly (some blocks run
    # straight into the next without padding, and are then read for exactly that many)
    counts = {}
    for c in cl:
        try: counts[tracks_in(b, c[1], c[3])] = counts.get(tracks_in(b, c[1], c[3]), 0) + 1
        except Exception: pass
    n = max(counts, key=counts.get)
    ref = next((c for c in cl if c[0].endswith('_S_001')), cl[0])
    tracks = map_tracks(b, names, IB, par, ref[1], n)
    rows = list(range(hand, hi + 1, 3))
    # a part held: the frames the game's animation carries it (off the gun, moving) with the hand on it (the palm on
    # the part still, within 6 mm, a turn of 6 degrees, from one frame to the next): the longest run, its middle frame
    # (nearest the palm wasn't a grip: a hand passing by). The hammer: its largest turn in the firing clips
    runs = {'mag': [], 'rack': []}
    hammer = None
    # a clip is used only if it reads as this skeleton's: its finger joints (rigid offsets) where the bind has them
    Bd = [inv(m) for m in IB]
    def off(k): L = mm(inv(Bd[par[k]]), Bd[k]); return [L[i][3] for i in range(3)]
    rigid = [(j, k) for j, k in enumerate(tracks) if '_Mid_' in names[k] or '_Tip_' in names[k]]
    used = skipped = 0
    for name, stream, frames, end in cl:
        try: Ps = [pose(b, stream, n, t) for t in range(frames)]
        except Exception: skipped += 1; continue
        errs = sorted(math.dist(off(k), Ps[0][j][1]) for j, k in rigid)
        if not errs or errs[len(errs) // 2] > 0.002: skipped += 1; continue
        used += 1
        prev = {}
        cur = {'mag': [], 'rack': []}
        for t, P in enumerate(Ps):
            W = {}
            for j, k in enumerate(tracks):
                L = qmat(*P[j]); W[k] = mm(W[par[k]], L) if par[k] in W else L
            S = {k: mm(W[k], IB[k]) for k in W}
            if root not in S or hand // 3 not in S: continue
            for part, prow, pt, need, reach in (('mag', mag, mid, 0.02, 0.12), ('rack', rack, rpt, 0.012, 0.09)):
                held = False
                if prow >= 0 and prow // 3 in S:
                    on, rest = apply(S[prow // 3], pt), apply(S[root], pt)
                    iv = inv(S[prow // 3]); hrel = mm(iv, S[hand // 3]); pp = apply(hrel, PALM)
                    moved, d = math.dist(on, rest), math.dist(pp, pt)
                    if moved >= need and d < reach:
                        if part in prev:
                            q, r0 = prev[part]
                            held = math.dist(pp, q) < 0.006 and turn(mm(inv(r0), hrel)) < math.radians(6)
                        prev[part] = (pp, hrel)
                        if held: cur[part].append((t, d, moved, [(r, mm(iv, S[r // 3])) for r in rows if r // 3 in S]))
                    else: prev.pop(part, None)
                if not held and cur[part]: runs[part].append((name, cur[part])); cur[part] = []
            if code == 'MGN' and name.endswith(FIRE) and 38 in S:
                rel = mm(inv(S[root]), S[38]); a = turn(rel)
                if a > math.radians(4) and (hammer is None or a > hammer[0]): hammer = (a, rel, name, t)
        for part in cur:
            if cur[part]: runs[part].append((name, cur[part]))
    log.append('%s: %d clips read, %d skipped (not this skeleton streams)' % (code, used, skipped))
    out = {}
    for part, rs in runs.items():
        if not rs: log.append('%s %s: none held' % (code, part)); continue
        name, run = max(rs, key=lambda r: (len(r[1]), -min(x[1] for x in r[1])))
        t, d, moved, rel = run[len(run) // 2]
        out[code + ':' + part] = (d, rel)
        log.append('%s %s: %s frames %d-%d (held %d), frame %d, palm %.1f cm from it, it %.1f cm out' % (
            code, part, name, run[0][0], run[-1][0], len(run), t, d * 100, moved * 100))
    if hammer:
        out[code + ':hammer'] = (-hammer[0], [(114, hammer[1])])
        log.append('%s hammer: %.0f deg (%s frame %d)' % (code, math.degrees(hammer[0]), hammer[2], hammer[3]))
    return out

# ---------------------------------------------------------------- the M249's reload by hand (NOTES 2026-12-09)
# Its reload (FP_HVY_S_101, 143 frames at 30 Hz) works five parts in turn: the box out and in (Heavy_Magazine, row
# 99), the top cover lifted and shut on its front hinge (Heavy_Case 93, the feed tray's Heavy_Clip 96 under it), the
# belt's four rounds (Heavy_Bullet1-4, 102-111) lifted from the box onto the tray; its draw (_S_102) racks the handle
# (Heavy_Slide 114). The rounds are the box's children and the clip the cover's (their offsets say so: the generic
# hierarchy above hangs them on the root, which leaves their tracks unmatched). Found by the parts' own motion: the
# cover's run up from shut to its first top, and back down from its last top; the rounds' last run of motion up to
# where they lie as at the clip's end. Written: the left hand's grip on each part ("HVY:mag", "rack", "cover" lifting,
# "coverdn" shutting, "belt" on the round it rides best, that round's row its dist), and the parts' poses frame by frame for the runtime to scrub by
# the hand ("HVY:cvup" the cover opening, "cvdn" shutting, both from shut to open: the cover from the root, a frame's
# number its bone; "bt102".."bt111" each round from the box)
M249 = {'root': 90, 'cover': 93, 'box': 99, 'rounds': (102, 105, 108, 111), 'slide': 114, 'hand': 15, 'hi': 60,
        'mid': (0.025, 0.035, 0.128), 'rack': (0.035, 0.077, 0.082)}
def m249_of(b, log):
    names, IB = skeleton(b); par, root = hierarchy(names)
    ix = {n: k for k, n in enumerate(names)}
    for k, n in enumerate(names):
        if n.startswith('Heavy_Bullet') and 'Heavy_Magazine' in ix: par[k] = ix['Heavy_Magazine']
    if 'Heavy_Clip' in ix and 'Heavy_Case' in ix: par[ix['Heavy_Clip']] = ix['Heavy_Case']
    cl = clips(b)
    counts = {}
    for c in cl:
        try: counts[tracks_in(b, c[1], c[3])] = counts.get(tracks_in(b, c[1], c[3]), 0) + 1
        except Exception: pass
    n = max(counts, key=counts.get)
    ref = next((c for c in cl if c[0].endswith('_S_001')), cl[0])
    tracks = map_tracks(b, names, IB, par, ref[1], n)
    m = M249; R, C, X, H = m['root'] // 3, m['cover'] // 3, m['box'] // 3, m['hand'] // 3
    rows = list(range(m['hand'], m['hi'] + 1, 3))
    def frames(suffix):
        c = next((c for c in cl if c[0].endswith(suffix)), None)
        if not c: return None, []
        out = []
        for t in range(c[2]):
            P = pose(b, c[1], n, t); W = {}
            for j, k in enumerate(tracks):
                L = qmat(*P[j]); W[k] = mm(W[par[k]], L) if par[k] in W else L
            out.append({k: mm(W[k], IB[k]) for k in W})
        return c[0], out
    def grip(S, part):  # the hand's rows from the part
        iv = inv(S[part]); return [(r, mm(iv, S[r // 3])) for r in rows if r // 3 in S]
    def palm(S, part): return apply(mm(inv(S[part]), S[H]), PALM)
    out = {}
    name, F = frames('_S_101')
    if not F: log.append('HVY m249: no reload clip'); return out
    # the cover: its turn from the root each frame
    ang = [turn(mm(inv(S[R]), S[C])) for S in F]
    lim = math.radians(1)
    moving = [t for t, a in enumerate(ang) if a > lim]
    if moving:
        a0 = max(moving[0] - 1, 0); top = a0
        while top + 1 < len(F) and (ang[top + 1] > ang[top] or ang[top] < 0.9 * max(ang)): top += 1
        z = min(moving[-1] + 1, len(F) - 1); s = z
        while s > 0 and ang[s - 1] > ang[s]: s -= 1
        up, dn = list(range(a0, top + 1)), list(range(z, s - 1, -1))
        for key, run in (('cvup', up), ('cvdn', dn)):
            if len(run) > 24: run = [run[round(i * (len(run) - 1) / 23)] for i in range(24)]
            out['HVY:' + key] = (float(run[-1]), [(t, mm(inv(F[t][R]), F[t][C])) for t in run])
        for key, run in (('cover', up), ('coverdn', dn)):
            t = run[len(run) // 2]
            out['HVY:' + key] = (float(t), grip(F[t], C))
        log.append('HVY cover: %s frames %d-%d up to %.0f deg (grip frame %d), %d-%d down (grip frame %d)' % (
            name, up[0], up[-1], math.degrees(ang[up[-1]]), up[len(up) // 2], dn[-1], dn[0], dn[len(dn) // 2]))
    # the belt: each round from the box, its last run of motion up to where it lies as at the clip's end
    rk = [r // 3 for r in m['rounds'] if r // 3 in F[0]]
    rel = [{k: mm(inv(S[X]), S[k]) for k in rk} for S in F]
    def off(t, u): return max(max(abs(rel[t][k][i][j] - rel[u][k][i][j]) for i in range(3) for j in range(4)) for k in rk)
    e = next((t for t in range(len(F)) if off(t, len(F) - 1) <= 0.0005), 0) if rk else 0
    if e > 0:
        a0 = e
        while a0 > 0 and off(a0, a0 - 1) > 0.0001: a0 -= 1
        run = list(range(a0, e + 1))
        if len(run) > 24: run = [run[round(i * (len(run) - 1) / 23)] for i in range(24)]
        for k in rk: out['HVY:bt%d' % (3 * k)] = (float(run[-1]), [(t, rel[t][k]) for t in run])
        # the round the palm rides best (least moved on it frame to frame)
        best = min(rk, key=lambda k: (sum(math.dist(palm(F[t], k), palm(F[t + 1], k)) for t in run[:-1]), k))
        t = run[len(run) // 2]
        out['HVY:belt'] = (float(3 * best), grip(F[t], best))  # (its dist the round's row: the part it's on)
        log.append('HVY belt: %s frames %d-%d, the hand on row %d (grip frame %d)' % (name, run[0], run[-1], 3 * best, t))
    # the box: out 2 cm or more, the palm nearest its middle (within 12 cm)
    cand = []
    for t, S in enumerate(F):
        d = math.dist(apply(S[X], m['mid']), apply(S[R], m['mid']))
        if d >= 0.02: cand.append((math.dist(palm(S, X), m['mid']), t, d))
    if cand and min(cand)[0] < 0.12:
        d, t, moved = min(cand)
        out['HVY:mag'] = (d, grip(F[t], X))
        log.append('HVY mag: %s frame %d, palm %.1f cm from it, it %.1f cm out' % (name, t, d * 100, moved * 100))
    # the handle: back 1.2 cm or more in the draw, the palm nearest it (within 9 cm)
    dname, D = frames('_S_102')
    S_ = m['slide'] // 3; cand = []
    for t, S in enumerate(D):
        if S_ not in S: continue
        d = math.dist(apply(S[S_], m['rack']), apply(S[R], m['rack']))
        if d >= 0.012: cand.append((math.dist(palm(S, S_), m['rack']), t, d))
    if cand and min(cand)[0] < 0.09:
        d, t, moved = min(cand)
        out['HVY:rack'] = (d, grip(D[t], S_))
        log.append('HVY rack: %s frame %d, palm %.1f cm from it, it %.1f cm back' % (dname, t, d * 100, moved * 100))
    return out

def write(path, grips):  # vr_gun.cpp: char key[16]; RackGrip { float dist; int n; int bone[24]; Aff rel[24] (3x4) }
    with open(path, 'wb') as f:
        for key in sorted(grips):
            d, rel = grips[key]
            f.write(key.encode().ljust(16, b'\0'))
            f.write(struct.pack('<fi', d, len(rel)))
            f.write(struct.pack('<24i', *([r for r, _ in rel] + [0] * (24 - len(rel)))))
            for k in range(24):
                m = rel[k][1] if k < len(rel) else [[0] * 4] * 3
                f.write(struct.pack('<12f', *[m[i][j] for i in range(3) for j in range(4)]))
def read(path):
    b = open(path, 'rb').read(); sz = 16 + 8 + 96 + 24 * 48; out = {}
    for o in range(0, len(b) - sz + 1, sz):
        key = b[o:o+16].split(b'\0')[0].decode(); d, n = struct.unpack_from('<fi', b, o + 16)
        bones = struct.unpack_from('<24i', b, o + 24)
        rel = [(bones[k], [list(struct.unpack_from('<12f', b, o + 120 + 48*k)[i*4:i*4+4]) + [] for i in range(3)]) for k in range(n)]
        out[key] = (d, [(r, m + [[0, 0, 0, 1]]) for r, m in rel])
    return out

if __name__ == '__main__':
    iso, outp = sys.argv[1], sys.argv[2]
    files, rd = disc_files(iso)
    grips = {}; log = []
    for code in GUNS:
        path = next((p for p in sorted(files) if p.endswith('/fpguns/bg1_%s.db' % code.lower())), None)
        if not path: log.append('%s: no file' % code); continue
        try: grips.update(grips_of(code, rd(path), log))
        except Exception as e: log.append('%s: failed (%s)' % (code, e))
        if code == 'HVY':
            try: grips.update(m249_of(rd(path), log))
            except Exception as e: log.append('HVY m249: failed (%s)' % e)
    write(outp, grips)
    print('\n'.join(log)); print('%d grips written to %s' % (len(grips), outp))
    if '--check' in sys.argv:
        learned = read(sys.argv[sys.argv.index('--check') + 1])
        for key in sorted(set(grips) & set(learned)):
            a, c = dict(grips[key][1]), dict(learned[key][1])
            if key.endswith('hammer'):
                print('%-12s turn disc %.0f, learned %.0f deg' % (key, -math.degrees(grips[key][0]), -math.degrees(learned[key][0]))); continue
            r = min(a) if a else None
            if r is None or r not in c: continue
            A, C = a[r], c[r]
            dt = math.dist(apply(A, PALM), apply(C, PALM))  # the palm on the part, both
            da = math.degrees(turn(mm(inv(A), C)))
            print('%-12s the palm on the part %.1f cm from the headset-learned one, the hand turned %.0f deg' % (key, dt * 100, da))
