#!/usr/bin/env python3
"""lane_check.py <run dir>: is the lane's formula exact, does each quad find its draw, and how far off is today's high fps?

Reads lane.txt (EMOTIONALSENSE_METRO_LANE_LOG), hfps.txt (EMOTIONALSENSE_HFPS_LOG with _LOG_ALL=1) and phase.txt
(EMOTIONALSENSE_PHASE_LOG) of one run. No game data is read or written."""
import bisect, collections, statistics as st, sys

GUEST = 1001 / 60000 * 1000            # ms per guest vblank


def load(d):
    K, N, U, F, P, I = {}, collections.defaultdict(list), collections.defaultdict(dict), {}, [], []
    M = collections.defaultdict(dict)
    for l in open(d + "/lane.txt"):
        f = l.split()
        if f[0] == "K" and len(f) in (9, 10):
            K[int(f[1])] = dict(us=int(f[2]), tick=int(f[3]), sp=int(f[4]), left=float(f[5]), per=float(f[6]), last=int(f[7]), bpm=float(f[8]), exact=float(f[9]) if len(f) == 10 else -1.0)
        elif f[0] == "I":
            I.append((int(f[1]), float(f[2])))
        elif f[0] == "N" and len(f) == 22:
            N[int(f[1])].append(dict(va=int(f[2], 16), kind=f[3], tick=int(f[4]), len=int(f[5]), lane=int(f[6]), type=int(f[7]), arg=float(f[8]), h8=float(f[9]),
                                     h12=float(f[10]), spd=float(f[11]), tpb=int(f[12]), line=float(f[13]), x0=float(f[14]), y0=float(f[15]), x1=float(f[16]),
                                     y1=float(f[17]), part=int(f[18]), clip=float(f[19]), b6=int(f[20]), b7=int(f[21])))
    for l in open(d + "/hfps.txt"):
        f = l.split()
        if f[0] == "F" and len(f) == 6: F[int(f[1])] = float(f[3])
        elif f[0] == "U" and len(f) == 16:
            U[int(f[1])][int(f[15], 16)] = dict(x0=float(f[3]), y0=float(f[4]), x1=float(f[5]), y1=float(f[6]), sy=float(f[8]), lane=int(f[9]), has=int(f[10]), dy=float(f[12]), eff=int(f[13]), grow=int(f[14]))
        elif f[0] == "M" and len(f) == 10:
            M[int(f[1])][int(f[2], 16)] = tuple(map(float, f[3:9])) + (int(f[9]),)
    for l in open(d + "/phase.txt"):
        f = l.split()
        if f[0] == "P" and len(f) in (8, 9): P.append((int(f[3]), float(f[4]), float(f[8]) if len(f) == 9 else 0.0))
    return K, N, U, F, P, I, M


def edges(n, tick):
    """top and bottom of the whole note at a (fractional) tick, as the game's own code computes them"""
    px = n["spd"] * 48.0 / n["tpb"]
    b = n["arg"] - (n["tick"] - tick) * px + 3.0
    if n["kind"] == "T":
        y0 = b - n["h12"]
        if n["type"] == 13: return y0 + 4.0, y0 + 4.0 + n["h8"] / 1.3        # the wide note
        return y0, y0 + n["h8"]
    if n["kind"] == "B":
        y0 = b - n["h12"] + 4.0
        return y0, y0 + n["h12"]
    top = b - n["len"] * px
    b = min(b, n["clip"])
    if n["b6"] >= 2 and n["b7"] == 0: b = min(b, n["line"])
    return top, b


def rect(n, parts, tick):
    """y0, y1 of the quad: a hold is a top cap, a body and a bottom cap, or one quad when it is shorter than its caps"""
    y0, y1 = edges(n, tick)
    if n["kind"] != "H": return y0, y1
    if parts > 1:
        cap = n["h12"]
        y0, y1 = ((y0, y0 + cap), (y0 + cap, y1 - cap), (y1 - cap, y1))[n["part"]]
    return max(y0, 0.0), max(y1, 0.0)


def pct(v, q): return sorted(v)[min(len(v) - 1, int(len(v) * q))] if v else 0.0


def main(d):
    K, N, U, F, P, I, M = load(d)
    vbs = sorted(K)
    parts = {}
    err, link, spds = collections.defaultdict(list), collections.Counter(), set()
    for vb in vbs:
        cnt = collections.Counter((n["tick"], n["lane"], n["kind"]) for n in N[vb])
        j = U.get(vb + 1)
        for n in N[vb]:
            k = cnt[(n["tick"], n["lane"], n["kind"])]
            parts[id(n)] = k
            spds.add((round(n["spd"], 3)))
            a, b = rect(n, k, K[vb]["tick"])
            err[n["kind"]].append(max(abs(a - n["y0"]), abs(b - n["y1"])))
            if j is None: link["frame without a journal"] += 1
            elif n["va"] in j:
                u = j[n["va"]]
                ok = max(abs(u[c] - n[c]) for c in ("x0", "y0", "x1", "y1")) < 0.07        # the renderer keeps 1/16 px
                link["linked, same rectangle" if ok else "linked, OTHER rectangle"] += 1
            else: link["thinner than half a pixel" if n["y1"] - n["y0"] < 0.5 or n["x1"] - n["x0"] < 0.02 else "outside the screen" if n["y1"] <= 0 else "NOT LINKED"] += 1
    print("== %s: %d frames, BPM %s, tempo injected %s, %d speeds %.2f..%.2f" % (d.split("/")[-1], len(vbs), sorted({round(k["bpm"], 1) for k in K.values()}), I, len(spds), min(spds), max(spds)))
    for k, v in sorted(err.items()): print("  formula %s: %d quads, median %.4f px, p99 %.4f, max %.4f, over 0.5 px: %d" % (k, len(v), st.median(v), pct(v, .99), max(v), sum(e > .5 for e in v)))
    print("  link:", dict(link))

    # the clock: tick shown by the game (whole) against the one with the timer's fraction, both against a straight line over 31 frames
    off = min(k["us"] / 1000.0 - (k["last"] - 2**32 if k["last"] > 2**31 else k["last"]) for k in K.values())
    ex = {vb: k["sp"] + 1 - (k["left"] - max(0.0, min(3.0, k["us"] / 1000.0 - off - (k["last"] - 2**32 if k["last"] > 2**31 else k["last"])))) / k["per"] for vb, k in K.items() if k["per"] > 0}
    rw, re_, truth, truth_x = [], [], {}, {}
    own = any(M.values())
    if own: ex = {vb: k["exact"] for vb, k in K.items() if k["exact"] >= 0}        # what the host marks with
    for i in range(len(vbs)):
        w = vbs[max(0, i - 15):i + 16]
        c = vbs[i]
        if any(v not in ex for v in w): continue
        if any(K[a]["last"] == K[b]["last"] for a, b in zip(w, w[1:])): continue        # the song stopped
        if len({round(K[v]["per"], 5) for v in w}) > 1 or w[-1] - w[0] > 40 or len(w) < 20: continue
        t = [(K[v]["us"] - K[c]["us"]) / 1000.0 for v in w]
        for src, out in ((lambda v: K[v]["tick"], rw), (lambda v: ex[v], re_)):
            y = [src(v) for v in w]
            mt, my = st.fmean(t), st.fmean(y)
            s = sum((a - mt) * (b - my) for a, b in zip(t, y)) / sum((a - mt) ** 2 for a in t)
            fit = my - s * mt
            out.append(src(c) - fit)
            (truth if out is rw else truth_x)[c] = (fit, s)
    if rw:
        sp = st.median(n["spd"] for vb in vbs for n in N[vb]) * 0.25
        print("  clock: whole tick sd %.3f tick = %.2f px, max %.2f px | with the fraction sd %.3f = %.2f px, max %.2f px" % (st.pstdev(rw), st.pstdev(rw) * sp, max(map(abs, rw)) * sp, st.pstdev(re_), st.pstdev(re_) * sp, max(map(abs, re_)) * sp))

    # what today's high fps shows: for each present, where each edge is drawn against where the formula puts it
    bad, tot, worst, reason, e_all, half, seen, skipped, frames, mv, marked, late = collections.Counter(), collections.Counter(), collections.defaultdict(float), collections.Counter(), [], collections.Counter(), 0, 0, set(), collections.Counter(), 0, []
    for jvb, phi, mvb in P:
        vb = jvb - 1
        if phi < 0 or vb not in truth or jvb not in U: continue
        vy = F.get(jvb, 0.0)
        fit, s = truth[vb]
        near = [{n["lane"]: n["spd"] for n in N[v]} for v in (vb - 1, vb, vb + 1) if v in N]
        if any(a.get(l, x) != x for a in near for l, x in near[-1].items()):        # the speed is moving: nobody knows the next one
            skipped += 1
            moving = True
        else:
            seen += 1
            moving = False
        for n in N[vb]:
            u = U[jvb].get(n["va"])
            if not u: continue
            sh = u["sy"] * phi
            d0 = u["y0"] + (sh if u["grow"] in (0, 1, 3) else 0.0)
            d1 = u["y1"] + (sh if u["grow"] in (0, 2, 3) else 0.0)
            m = M[jvb].get(n["va"])
            at = fit + s * GUEST * phi
            if m:
                marked += 1
                late.append((fit + s * GUEST * phi - at_) / s if (at_ := truth_x[vb][0] + truth_x[vb][1] * ((m[6] - K[vb]["us"]) / 1000 + GUEST * mvb)) else 0)
                at = truth_x[vb][0] + truth_x[vb][1] * ((m[6] - K[vb]["us"]) / 1000 + GUEST * mvb)
                d0, d1 = (max(m[4], min(y + m[5] * mvb, h)) for y, h in ((m[0], m[2]), (m[1], m[3])))
            t0, t1 = rect(n, parts[id(n)], at)
            if m and n["tick"] >= K[vb]["tick"] and at > n["tick"]: continue        # held at the place of a perfect hit until the game judges it
            if t1 - t0 < 0.5 or t0 > n["line"]: continue
            e = max(abs(d0 - t0), abs(min(d1, n["clip"]) - t1))
            name = {"T": "note", "B": "bar line"}.get(n["kind"]) or ("hold body" if parts[id(n)] > 1 and n["part"] == 1 else "hold end")
            if moving:
                mv[name] += 1
                mv[name, "bad"] += e > 2.0
                mv[name, "still"] += e > 2.0 and u["has"] and not u["eff"] and not u["lane"] and not u["grow"]
                continue
            tot[name] += 1; e_all.append(e); half[name] += e > 0.5
            if e > 2.0:
                frames.add((jvb, phi))
                bad[name] += 1; worst[name] = max(worst[name], e)
                why = "new at the top" if not u["has"] and u["y0"] < 24 else "no pair" if not u["has"] else "taken as an effect" if u["eff"] else "taken as still" if not u["lane"] and not u["grow"] else "moved, wrong place"
                reason[(name, why)] += 1
    if tot:
        print("  today, %d moved presents at steady speed (%d more with the speed changing, below), %d of them (%.1f %%) with something over 2 px: error median %.2f px, p99 %.2f" % (seen, skipped, len(frames), 100 * len(frames) / seen, st.median(e_all), pct(e_all, .99)))
        for k in sorted(tot): print("    %-9s %6d of %7d (%.2f %%), worst %.1f px, over 0.5 px %.0f %%  %s" % (k, bad[k], tot[k], 100 * bad[k] / tot[k], worst[k], 100 * half[k] / tot[k], ", ".join("%s %d" % (w, c) for (a, w), c in reason.most_common() if a == k)))
    for k in [k for k in mv if isinstance(k, str)]: print("    speed changing: %-9s %6d of %7d (%.2f %%) over 2 px, %d of them left still" % (k, mv[k, "bad"], mv[k], 100 * mv[k, "bad"] / mv[k], mv[k, "still"]))
    if own:
        print("  against the delay of the guessed lane: mean %+.2f ms" % -st.fmean(late))
        t, last, back, steps = None, None, 0, []        # the song time each present shows, from the marks
        for jvb, phi, mvb in P:
            m = next(iter(M[jvb].values()), None) if phi >= 0 else None
            now = m[6] / 1000 + mvb * GUEST if m else None
            if now is not None and last is not None and now - last < 100:
                back += now < last - 0.01
                steps.append(now - last)
            last = now
        med = st.median(steps)
        print("  song time between presents: median %.2f ms, p1 %.2f, p99 %.2f, sd %.2f, steps back %d of %d" % (med, pct(steps, .01), pct(steps, .99), st.pstdev(steps), back, len(steps)))
    tagged = {(vb + 1, n["va"]) for vb in vbs for n in N[vb]}
    fp = [u for j in U if j - 1 in N for a, u in U[j].items() if (u["lane"] or u["grow"]) and (j, a) not in tagged]
    print("  marked by the host: %d of %d edges pairs checked" % (marked, sum(tot.values()) + sum(v for k, v in mv.items() if isinstance(k, str))))
    print("  other things moved as if they were notes: %d draws in %d frames" % (len(fp), len(vbs)))


if __name__ == "__main__":
    for d in sys.argv[1:]: main(d.rstrip("/"))
