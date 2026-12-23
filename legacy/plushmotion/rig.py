"""The ONE template skeleton every animal shares. Rest rotations are all identity.

The *_skin / belly / cheek / eye joints are leaves, so squash and stretch never
shears the limbs or the head."""
import numpy as np
from .mathx import rx

SIDES = (("L", 1.0), ("R", -1.0))          # its left is +X when facing +Z

class Rig:
    def __init__(self, sp):
        b = sp["body"]; hr = sp["head_r"]; e = sp["ear"]; t = sp["tail"]
        self.sp = sp; self.names = []; self.parent = {}; self.rest = {}
        def J(n, p, pos): self.names.append(n); self.parent[n] = p; self.rest[n] = np.array(pos, float)
        J("root", None, (0, 0, 0))
        J("hips", "root", (0, .135*b, -.055*b)); J("hips_skin", "hips", (0, .135*b, -.055*b))
        J("belly", "hips", (0, .118*b, .012*b))
        J("chest", "hips", (0, .145*b, .055*b)); J("chest_skin", "chest", (0, .145*b, .055*b))
        J("neck", "chest", (0, .185*b, .080*b))
        H = np.array((0, .185*b + hr*.88, .080*b + hr*.42)); J("head", "neck", H)
        self.head_c = H
        for s, x in SIDES:
            J("cheek_"+s, "head", H + (x*hr*.52, -hr*.32, hr*.62))
            J("eye_"+s, "head", H + (x*hr*.40, hr*.10, hr*.86))
            J("glint_"+s, "head", H + (x*hr*.40, hr*.10, hr*.86))
            J("brow_"+s, "head", H + (x*hr*.40, hr*.42, hr*.80))
            a = np.radians(e["splay"]); d = np.array((x*np.sin(a), np.cos(a), 0))
            base = H + (x*e["x"], e["y"], e["z"])
            J("ear1_"+s, "head", base); J("ear2_"+s, "ear1_"+s, base + d*e["len"]*.5)
            setattr(self, "ear_tip_"+s, base + d*e["len"])
        J("mouth", "head", H + (0, -hr*.42, hr*.9))
        J("mouth_L", "head", H + (hr*.24, -hr*.42, hr*.9)); J("mouth_R", "head", H + (-hr*.24, -hr*.42, hr*.9))
        J("mouth_open", "head", H + (0, -hr*.55, hr*.85))
        tb = np.array((0, .165*b, -.135*b)); td = np.array((0, .62, -.78))
        self.tail_dir = td; J("tail1", "hips", tb); J("tail2", "tail1", tb + td*t["len"]*.5); self.tail_tip = tb + td*t["len"]
        self.paw_r = .031*b
        for leg, par, z, y in (("F", "chest", .068*b, .112*b), ("H", "hips", -.082*b, .108*b)):
            for s, x in SIDES:
                k = leg + s; X = x*.060*b
                J("up_"+k, par, (X, y, z)); J("lo_"+k, "up_"+k, (X*1.04, y*.62, z + (.006 if leg == "H" else -.006)))
                J("paw_"+k, "lo_"+k, (X*1.06, .029*b, z + .004))
        self.seat_y = float(self.rest["paw_HL"][1] + .004)                              # height of a hind paw when seated
        self.idx = {n: i for i, n in enumerate(self.names)}
        self.offset = {n: self.rest[n] - (self.rest[p] if (p := self.parent[n]) else 0) for n in self.names}
        # spheres (joint, offset, radius) used for ground contact and paw/tummy collision
        self.torso = [("hips_skin", np.zeros(3), .083*b), ("belly", np.zeros(3), .086*b), ("chest_skin", np.zeros(3), .076*b)]
        i = np.arange(48) + .5; ph = np.arccos(1 - 2*i/48); th = np.pi*(1 + 5**.5)*i
        self.dirs = np.c_[np.cos(th)*np.sin(ph), np.cos(ph), np.sin(th)*np.sin(ph)]
        self.support = [(j, d*r) for j, _, r in self.torso for d in self.dirs]          # points that may rest on the floor
    def set_support(self, part):
        """Take the floor contact points from the real skin instead of the spheres."""
        own = part["joints"][:, 0]; w = part["weights"][:, 0]; s = []
        for j, _, _ in self.torso:
            q = part["pos"][(own == self.idx[j]) & (w > .3)] - self.rest[j]
            if len(q): s += [(j, q[k]) for k in sorted(set((self.dirs @ q.T).argmax(1).tolist()))]
        if s: self.support = s
        dn = np.array([0, -np.cos(np.radians(78)), -np.sin(np.radians(78))]); dn[2] *= -1 if (rx(-78) @ dn)[1] > -.9 else 1   # what points down once the hind paw tips up
        e = [((part["pos"][own == self.idx[k]] - self.rest[k]) @ dn).max() for k in ("paw_HL", "paw_HR") if (own == self.idx[k]).any()]
        if e: self.seat_y = float(np.clip(max(e), self.rest["paw_HL"][1], .06))
    def move(self, n, pos):
        """Move one joint without moving its children (rest rotations are identity)."""
        self.rest[n] = np.asarray(pos, float)
        for k in self.names:
            p = self.parent[k]; self.offset[k] = self.rest[k] - (self.rest[p] if p else 0)
    def to_dict(self):
        return {"species": self.sp, "paw_r": self.paw_r, "seat_y": self.seat_y, "torso_r": [t[2] for t in self.torso], "support": [[j, *np.round(q, 6).tolist()] for j, q in self.support], "joints": [[n, self.parent[n], self.rest[n].round(6).tolist()] for n in self.names]}
    @classmethod
    def from_dict(cls, d):
        r = cls(d["species"]); r.paw_r = d["paw_r"]; r.seat_y = d["seat_y"]; r.torso = [(t[0], t[1], q) for t, q in zip(r.torso, d["torso_r"])]
        r.rest = {n: np.array(p, float) for n, _, p in d["joints"]}; r.move("root", r.rest["root"]); r.head_c = r.rest["head"]; r.support = [(q[0], np.array(q[1:], float)) for q in d["support"]]; return r
