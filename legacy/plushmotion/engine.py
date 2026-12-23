"""Runtime. Same code bakes GLB clips and runs live:  rt.play(script); rt.update(dt)

prompt -> script -> target CONTROLS -> springs -> life layer -> IK pose -> joint TRS

Springs sit between the script and the pose, so changing script at any moment
blends by itself. The whole file is plain maths: port it 1:1 to C++/Kotlin."""
import json, os
import numpy as np
from .mathx import rx, ry, rz, euler, arc, two_bone, mat_to_quat

_D = os.path.join(os.path.dirname(__file__), "data")
def load(n):
    with open(os.path.join(_D, n + ".json"), encoding="utf-8") as f: return json.load(f)
CTL = load("controls"); EMO = load("emotions"); ACT = load("actions")
NAMES = list(CTL["controls"]); I = {n: i for i, n in enumerate(NAMES)}
DEF = np.array([CTL["controls"][n]["default"] for n in NAMES], float)
LO = np.array([CTL["controls"][n]["min"] for n in NAMES], float); HI = np.array([CTL["controls"][n]["max"] for n in NAMES], float)
_S = np.array([CTL["_springs"][CTL["controls"][n]["spring"]] for n in NAMES], float)
STEP = 1/120

class Rng:
    """Tiny portable generator, identical in the C++ runtime."""
    def __init__(self, seed): self.s = (seed*2654435761 + 1013904223) & 0xFFFFFFFF
    def random(self): self.s = (self.s*1664525 + 1013904223) & 0xFFFFFFFF; return self.s/4294967296.0
    def uniform(self, a, b): return a + (b - a)*self.random()
    def integers(self, n): return int(self.random()*n)

def smooth(x): x = np.clip(x, 0, 1); return x*x*(3-2*x)
def vec(d):
    v = np.zeros(len(NAMES))
    for k, x in d.items(): v[I[k]] = x
    return v

def sample_keys(keys, t):
    if t <= keys[0][0]: return keys[0][1]
    for (t0, a), (t1, b) in zip(keys, keys[1:]):
        if t < t1: return a + (b - a)*smooth((t - t0)/max(t1 - t0, 1e-6))
    return keys[-1][1]

class Clip:
    """One action on the timeline."""
    def __init__(self, a, at, speed=1.0, amount=1.0):
        self.keys = [(t, vec(k)) for t, k in a["keys"]]; self.dur = a["dur"]; self.at = at; self.sp = speed; self.k = amount
        self.hops = a.get("hop", []); self.spins = a.get("spin", [])
    @property
    def end(self): return self.at + self.dur/self.sp
    def eval(self, t):
        u = (t - self.at)*self.sp
        if u < 0 or u > self.dur: return None, 0., 0.
        hop = sum(4*h*self.k*(x := (u-a)/(b-a))*(1-x) for a, b, h in self.hops if a < u < b)
        spin = sum(d*smooth((u-a)/(b-a)) for a, b, d in self.spins)
        return sample_keys(self.keys, u)*self.k, hop, spin

class Runtime:
    def __init__(self, rig, seed=0):
        self.rig = rig; self.rng = Rng(seed)
        f, z, r = _S.T; w = 2*np.pi*f; self.k1 = z/(np.pi*f); self.k2 = 1/w**2; self.k3 = r*z/w
        self.y = DEF.copy(); self.v = np.zeros_like(self.y); self.px = DEF.copy()
        self.t = 0.; self.acc = 0.; self.breath = 0.; self.wag = 0.; self.rub = 0.; self.step = 0.
        self.blink_at = 1.0; self.blink = -1.; self.hop = 0.; self.hop_res = 0.; self.spin = 0.; self.spin_res = 0.
        self.ear = np.zeros(4); self.tail = np.zeros(4); self.prev_h = None; self.prev_v = np.zeros(3)
        self.play({"emotion": "neutral"})

    def play(self, script):
        """script must already be validated (see director.validate)."""
        self.hop_res = self.hop; self.spin_res = (self.spin + 180) % 360 - 180; self.hop = self.spin = 0.
        e = EMO[script.get("emotion", "neutral")]; k = float(script.get("intensity", 1)); self.energy = float(script.get("energy", .5))
        base = DEF + (np.array([e["pose"].get(n, d) for n, d in zip(NAMES, DEF)]) - DEF)*k
        for n, x in script.get("overrides", {}).items(): base[I[n]] = x
        self.base = base; self.t0 = self.t; self.fid = e["fidgets"]; self.every = e["every"]; self.fidget = None
        self.loop = bool(script.get("loop", False)); self.duration = float(script.get("duration", 0)) or None
        sp = .75 + .5*self.energy; am = .7 + .6*self.energy; self.clips = []; at = .35
        for p in script.get("phases", []):
            a = ACT[p["do"]] if p["do"] != "custom" else {"dur": p["keys"][-1]["t"], "keys": [[q["t"], {n: x for n, x in q.items() if n != "t"}] for q in p["keys"]]}
            for _ in range(int(p.get("repeat", 1))):
                at = float(p.get("at", at)) if _ == 0 else at
                c = Clip(a, at, sp if p["do"] != "custom" else 1., (am if p["do"] != "custom" else 1.)*float(p.get("amount", 1))); self.clips.append(c); at = c.end + .1
        self.script_end = max([c.end for c in self.clips], default=0.)
        self.next_fid = self.script_end + self.rng.uniform(.3, 1.0)
        self.period = max(self.duration or 0, self.script_end + .4) if self.loop and self.clips else None

    @property
    def done(self): return self.t - self.t0 >= max(self.duration or 0, self.script_end)

    def update(self, dt):
        """Advance and return {joint: (t[3], quat_xyzw[4], s[3])} in local space."""
        self.acc += dt
        while self.acc >= STEP - 1e-9: self._tick(STEP); self.acc -= STEP
        return self.pose()

    def _tick(self, dt):
        self.t += dt; t = self.t - self.t0; tl = t % self.period if self.period else t
        x = self.base.copy(); hop = spin = 0.
        for c in self.clips:
            v, h, s = c.eval(tl)
            if v is not None: x += v; hop += h; spin += s
        if not self.period and t > self.next_fid:                       # keep it alive after the script ends
            n = self.fid[self.rng.integers(len(self.fid))]
            self.fidget = Clip(ACT[n], t, self.rng.uniform(.85, 1.1)*(.8+.4*self.energy), self.rng.uniform(.7, 1.))
            self.next_fid = self.fidget.end + self.rng.uniform(*self.every)
        if self.fidget:
            v, h, s = self.fidget.eval(t)
            if v is not None: x += v; hop += h; spin += s
        x[I["gaze_x"]] += .12*np.sin(self.t*1.7)*np.sin(self.t*.53); x[I["head_yaw"]] += 1.5*np.sin(self.t*.71); x[I["head_roll"]] += 1.2*np.sin(self.t*.47+1)
        x = np.clip(x, LO, HI)
        xd = (x - self.px)/dt; self.px = x                               # second order dynamics: anticipation + overshoot
        k2 = np.maximum(self.k2, np.maximum(dt*dt/2 + dt*self.k1/2, dt*self.k1))
        self.y = self.y + dt*self.v; self.v = self.v + dt*(x + self.k3*xd - self.y - self.k1*self.v)/k2
        g = np.exp(-9*dt); self.hop_res *= g; self.spin_res *= g; self.hop = hop; self.spin = spin
        c = self.y; self.breath += dt*max(c[I["breath_rate"]], .05)*2*np.pi; self.wag += dt*2*np.pi*(2.2 + 2.2*self.energy); self.rub += dt*2*np.pi*.8
        self.step += dt*2*np.pi*2.6
        if self.blink < 0 and self.t > self.blink_at: self.blink = 0.
        if self.blink >= 0:
            self.blink += dt
            if self.blink > .2: self.blink = -1.; self.blink_at = self.t + (.25 if self.rng.random() < .15 else self.rng.uniform(1.6, 4.5))
        # ears and tail hang on their own springs and are dragged by head/body motion
        hv = np.array([self.v[I["head_yaw"]], self.v[I["head_pitch"]], self.v[I["head_roll"]]])
        hy = self.hop + self.hop_res + c[I["body_y"]]; vy = 0. if self.prev_h is None else (hy - self.prev_h)/dt; self.prev_h = hy
        ay = np.clip((vy - self.prev_v[0])/dt, -25, 25); self.prev_v[0] = vy
        for st, w, z, drive in ((self.ear, 15., .28, np.array([-1.5*vy*30 - .10*hv[1], .05*hv[0] + .08*hv[2]])), (self.tail, 17., .3, np.array([-1.0*vy*30, -.03*hv[0]]))):
            a = w*w*(np.clip(drive, -45, 45) - st[:2]) - 2*z*w*st[2:]; st[2:] += a*dt; st[:2] += st[2:]*dt

    # ---------------------------------------------------------------- pose
    def pose(self):
        g = self.rig; R0 = g.rest; O = g.offset; b = g.sp["body"]; c = {n: float(x) for n, x in zip(NAMES, self.y)}
        W = {}; P = {}; S = {}                                            # world rot / pos (inside root), leaf scale
        sit, lie = np.clip(c["sit"], 0, 1.05), np.clip(c["lie"], 0, 1); down = min(max(sit, lie), 1.)
        br = np.sin(self.breath) ; bd = c["breath_depth"]*(.6 + .4*down)
        tr = c["tremble"]*np.array([np.sin(self.t*71), np.sin(self.t*83+1)])*.0011
        P["root"] = np.zeros(3); W["root"] = np.eye(3)
        # torso
        W["hips"] = rx(-72*sit + c["lean"]) @ rz(c["body_roll"]*(1-sit)) if sit < .5 else rz(-c["body_roll"]*.6) @ rx(-72*sit + c["lean"])
        W["chest"] = W["hips"] @ rx(c["slump"]*(1 - .5*(1-sit)))
        sq = c["squash"]; up = 1 + sq; side = 1/np.sqrt(max(up, .3))
        vert = np.array([side, up, side]); lying = np.array([side, side, up]); axis = vert*(1-sit) + lying*sit
        fat = 1 + .36*c["belly"]; S["hips_skin"] = axis.copy()
        S["belly"] = axis*np.array([fat*(1+.045*bd*br), fat*(1+.075*bd*br), 1+.12*c["belly"]])
        S["chest_skin"] = axis*(1 + .035*bd*np.sin(self.breath-.6))
        L = {"hips": np.zeros(3)}; L["chest"] = W["hips"] @ O["chest"]*(1 + sq*.6)
        ctr = {}
        for j, _, _ in g.torso: par = "chest" if j == "chest_skin" else "hips"; ctr[j] = (L[par] + W[par] @ (O[j] + (np.array([0, -.020*b*c["belly"], 0]) if j == "belly" else 0)), W[par])
        lo = min(ctr[j][0][1] + ctr[j][1][1] @ (S[j]*q) for j, q in g.support)      # sit/lie height comes from real contact
        stand = R0["hips"][1]*(1 + sq*.7) + c["body_y"]
        P["hips"] = np.array([tr[0], max(stand*(1-down) - lo*down, .002 - lo) + .003*down + .001*br*bd, R0["hips"][2]*(1 - .4*sit)])
        for j in ("hips_skin", "belly"): P[j] = P["hips"] + W["hips"] @ O[j]; W[j] = W["hips"]
        P["belly"] = P["belly"] + W["hips"] @ np.array([0, -.020*b*c["belly"], 0])
        P["chest"] = P["hips"] + L["chest"]; P["chest_skin"] = P["chest"]; W["chest_skin"] = W["chest"]
        # head keeps its own orientation, it only inherits a bit of the lean
        inh = .35*(c["lean"] + c["slump"]*.6)
        hp = c["head_pitch"] + inh*.6 + 1.2*bd*br
        W["neck"] = euler(c["head_yaw"]*.4, hp*.5 + (-72*sit)*.10, c["head_roll"]*.4); W["head"] = euler(c["head_yaw"], hp, c["head_roll"])
        P["neck"] = P["chest"] + W["chest"] @ O["neck"]*(1 + sq*.5)
        P["head"] = P["neck"] + W["neck"] @ O["head"] + np.array([tr[1], -.012*lie, .012*lie])
        H = lambda n, d=(0, 0, 0): P["head"] + W["head"] @ (O[n] + np.asarray(d, float))
        hr = g.sp["head_r"]; bl = 0. if self.blink < 0 else np.sin(np.pi*min(self.blink/.2, 1))
        eo = np.clip(c["eye_open"]*(1-bl), .09, 1.25)
        for s, x in (("L", 1.), ("R", -1.)):
            gx, gy = np.clip(c["gaze_x"], -1.2, 1.2), np.clip(c["gaze_y"], -1.2, 1.2)
            P["eye_"+s] = H("eye_"+s, (gx*hr*.055, gy*hr*.045 - (1-min(eo, 1))*hr*.02, -abs(gx)*hr*.012 - x*gx*hr*.02)); W["eye_"+s] = W["head"]
            S["eye_"+s] = np.array([1 + .10*(1-min(eo, 1)), eo, 1])
            P["glint_"+s] = P["eye_"+s]; W["glint_"+s] = W["head"]; S["glint_"+s] = np.full(3, np.clip((eo - .22)/.35, .02, 1))
            P["brow_"+s] = H("brow_"+s, (-x*max(c["brow_angle"], 0)*hr*.05, c["brow_raise"]*hr*.10 - (1-min(c["eye_open"], 1))*hr*.10, .001)); W["brow_"+s] = W["head"] @ rz(x*32*c["brow_angle"])
            P["cheek_"+s] = H("cheek_"+s); W["cheek_"+s] = W["head"]; S["cheek_"+s] = np.full(3, 1 + .24*c["cheek_puff"])
            P["mouth_"+s] = H("mouth_"+s, (-x*hr*.03*abs(c["mouth"]), c["mouth"]*hr*.135, 0)); W["mouth_"+s] = W["head"]
            d, sw = self.ear[0], self.ear[1]; lift = c["ear_lift"]; kind = g.sp["ear"]["kind"]
            droop = {"long": 62, "round": 58, "floppy": 10}[kind]; perk = {"long": 8, "round": 8, "floppy": -34}[kind]
            ang = (-lift*droop if lift < 0 else -abs(lift)*perk if kind != "floppy" else lift*perk) - d*(.7 if kind != "round" else .25)
            sgn = -x if kind != "floppy" else x*.6
            if kind == "floppy": sgn = x*.5; ang = max(lift, 0)*24 + abs(d)*.8          # heavy ears hang down whatever the head does
            EB = W["head"] if kind != "floppy" else euler(c["head_yaw"], hp*.25, c["head_roll"]*.35)
            W["ear1_"+s] = EB @ rz(sgn*ang*.6 + sw*.4) @ rx(-.25*d); W["ear2_"+s] = W["ear1_"+s] @ rz(sgn*ang*.7 + sw*.6) @ rx((18 if lift < 0 and kind != "floppy" else 0)*abs(lift) - .3*d)
            P["ear1_"+s] = H("ear1_"+s); P["ear2_"+s] = P["ear1_"+s] + W["ear1_"+s] @ O["ear2_"+s]
        P["mouth"] = H("mouth", (0, -c["mouth"]*hr*.035, 0)); W["mouth"] = W["head"]
        mo = np.clip(c["mouth_open"], 0, 1); P["mouth_open"] = H("mouth_open", (0, 0, .001 - .02*(mo < .04))); W["mouth_open"] = W["head"]; S["mouth_open"] = np.array([.35+.65*mo, max(mo, .02), max(mo, .05)])
        # tail
        wag = np.sin(self.wag)*c["tail_wag"]*38; wag2 = np.sin(self.wag-.9)*c["tail_wag"]*30
        W["tail1"] = W["hips"] @ euler(wag + self.tail[1], 0, 0) @ rx(38*c["tail_lift"]*(1-sit) + (82 + 8*c["tail_lift"])*sit - .5*self.tail[0]); P["tail1"] = P["hips"] + W["hips"] @ O["tail1"]
        W["tail2"] = W["tail1"] @ euler(wag2, 14*c["tail_lift"] - .7*self.tail[0], 0); P["tail1"][1] = max(P["tail1"][1], g.sp["tail"]["r"]*1.05)     # a seated tail is pushed up by the floor, not through it
        P["tail2"] = P["tail1"] + W["tail1"] @ O["tail2"]; P["tail2"][1] = max(P["tail2"][1], g.sp["tail"]["r"]*1.05)
        # limbs: every paw is an IK target
        turnv = np.clip(abs(self.v[I["turn"]])/60, 0, 1)*(1-down)
        air = np.clip((self.hop + self.hop_res)/.05, 0, 1); py = R0["paw_HL"][1]; bc = P["belly"]; brd = g.torso[1][2]*(1+.36*c["belly"])
        for s, x in (("L", 1.), ("R", -1.)):
            ph = self.step + (0 if x > 0 else np.pi)
            for leg in "FH":
                k = leg + s; par = "chest" if leg == "F" else "hips"; a = P[par] + W[par] @ O["up_"+k]
                shuf = turnv*max(0, np.sin(ph + (np.pi if leg == "H" else 0)))*.022
                f = R0["paw_"+k] + np.array([tr[0], shuf + air*.012, -air*.018 if leg == "H" else air*.014])
                if leg == "F": f = f + np.array([0, .055, .045])*np.clip(c["paw_lift_"+s], 0, 1)
                pole = np.array([0, 0, 1.]) if leg == "H" else np.array([x*.2, 0, -1.])
                if leg == "H":
                    tap = c["foot_tap"]*(1 if x > 0 else 0)
                    q = np.array([x*(.088*b + .010*c["belly"]), g.seat_y, P["hips"][2] + .128*b]); tapR = -78 + 26*tap
                    pole = pole*(1-down) + np.array([x*.7, .6, .2])*down
                    ql = np.array([x*.10*b, py, R0["paw_"+k][2] - .030*b])
                else:
                    q = a + np.array([x*.034, -.062, .046])*b
                    front = bc + np.array([x*.036*b, .012, brd*.98])
                    rub = c["belly_rub"]*c["arm_belly"]; front = front + np.array([np.sin(self.rub)*.016, np.cos(self.rub)*.014*x, -.002])*rub
                    cr = P["chest"] + np.array([-x*.012*b, -.030*b + x*.012*b, .096*b + (.012 if x > 0 else 0)])
                    ey = P["eye_"+s] + W["head"] @ np.array([x*.010, -.016, .026])
                    upx = np.clip(c["arm_up_"+s], 0, 1); uu = a + np.array([x*(.085 - .02*upx), .075, .035])*b
                    for w, tgt in ((c["arm_belly"], front), (c["arm_cross"], cr), (upx, uu), (c["arm_eyes"], ey)): q = q + (tgt - q)*np.clip(w, 0, 1.05)
                    if c["arm_eyes"] < .3:                                  # keep paws outside the tummy
                        dv = q - bc; n = np.linalg.norm(dv); mn = brd + g.paw_r*.55
                        if n < mn: q = bc + dv/(n+1e-9)*mn
                    ql = np.array([x*.075*b, py, R0["paw_"+k][2] + .040*b])
                tgt = f*(1-down) + (q*sit + ql*lie)/max(sit+lie, 1e-6)*down
                tgt[1] = max(tgt[1], py*(1 - .1*down))
                l1, l2 = np.linalg.norm(O["lo_"+k]), np.linalg.norm(O["paw_"+k])
                el, en = two_bone(a, tgt, l1, l2, pole, 1.75 if leg == "F" and c["arm_eyes"] > .2 else 1.4)
                P["up_"+k], P["lo_"+k], P["paw_"+k] = a, el, en
                W["up_"+k] = arc(O["lo_"+k], el - a); W["lo_"+k] = arc(O["paw_"+k], en - el)
                if leg == "H": W["paw_"+k] = ry(x*14*sit) @ rx(tapR*sit)
                else:
                    pr = arc(np.array([0, -1., 0]), en - el); W["paw_"+k] = pr if sit > .5 else np.eye(3)
                    if .02 < sit < .98: W["paw_"+k] = _nlerp(np.eye(3), pr, sit)
        # to local TRS
        out = {}; one = np.ones(3); yaw = c["turn"] + self.spin + self.spin_res
        for n in g.names:
            p = g.parent[n]; s = np.clip(S.get(n, one), .02, 3)
            if p is None: out[n] = (np.array([0, self.hop + self.hop_res, 0]), mat_to_quat(ry(yaw)), one)
            else: out[n] = (W[p].T @ (P[n] - P[p]), mat_to_quat(W[p].T @ W[n]), s)
        return out

def _nlerp(A, B, t):
    a, b = mat_to_quat(A), mat_to_quat(B); b = b if a @ b >= 0 else -b
    from .mathx import quat_to_mat
    return quat_to_mat(a*(1-t) + b*t)

def bake(rig, script, seconds=None, fps=30, seed=1, loop=False, pre=None):
    """-> times[F], {joint: (T[F,3], Q[F,4], S[F,3])}. loop=True settles first, then cross-blends the seam."""
    rt = Runtime(rig, seed); blend = .6 if loop else 0.
    if pre: rt.play(pre); rt.update(2.)
    rt.play(script); seconds = seconds or script.get("duration") or max(rt.script_end + 1., 4.)
    if loop: rt.update(rt.period if rt.period else 2.5)
    if loop and rt.period: seconds = rt.period
    n = int(round(seconds*fps)); m = int(round(blend*fps)); fr = [rt.pose()] + [rt.update(1/fps) for _ in range(n+m)]
    tr = {}
    for j in rig.names:
        T, Q, S = (np.array([f[j][i] for f in fr]) for i in range(3))
        for i in range(1, len(Q)):
            if Q[i] @ Q[i-1] < 0: Q[i] = -Q[i]
        if m:                                                             # frames n..n+m fade out over frames 0..m
            for A in (T, Q, S):
                tail = A[n:n+m+1].copy()
                if A is Q: tail[(tail*A[:m+1]).sum(1) < 0] *= -1
                w = smooth(np.arange(m+1)/m)[:, None]; A[:m+1] = tail*(1-w) + A[:m+1]*w
            Q /= np.linalg.norm(Q, axis=1)[:, None]
            T[n], Q[n], S[n] = T[0], Q[0], S[0]
        tr[j] = (T[:n+1], Q[:n+1], S[:n+1])
    return np.arange(n+1)/fps, tr
