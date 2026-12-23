// plush_runtime.hpp - header-only C++17 runtime. No dependencies, no GPU, no allocation-heavy work per frame.
// A 1:1 port of plushmotion/engine.py. tests/test_kit.py checks both give the same pose.
//   plush::Runtime rt(plush::Data::load("plush_data.json"), plush::Rig::parse(rig_json));
//   rt.play(script_json);             // the "script" object returned by POST /v1/motions
//   const auto& pose = rt.update(dt); // local TRS for every joint in rig.names order
// Pass only scripts that went through director.validate (the server always does this).
#pragma once
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
namespace plush {
constexpr double PI = 3.14159265358979323846;
// ---------------------------------------------------------------- JSON
struct Json {
  enum K { Null, Bool, Num, Str, Arr, Obj } k = Null; double n = 0; std::string s; std::vector<Json> a; std::vector<std::pair<std::string, Json>> o;
  const Json* find(const std::string& x) const { for (auto& p : o) if (p.first == x) return &p.second; return nullptr; }
  const Json& at(const std::string& x) const { auto* p = find(x); if (!p) throw std::runtime_error("missing key " + x); return *p; }
  double num(const std::string& x, double d) const { auto* p = find(x); return p && p->k == Num ? p->n : d; }
  static Json parse(const std::string& t) { size_t i = 0; Json j = val(t, i, 0); ws(t, i); if (i != t.size()) bad(); return j; }
 private:
  [[noreturn]] static void bad() { throw std::runtime_error("invalid JSON"); }
  static void ws(const std::string& t, size_t& i) { while (i < t.size() && std::isspace((unsigned char)t[i])) ++i; }
  static std::string str(const std::string& t, size_t& i) {
    std::string r; if (t[i] != '"') bad(); for (++i; i < t.size() && t[i] != '"'; ++i) { if (t[i] == '\\') { if (++i >= t.size()) bad(); if (t[i] == 'u') { i += 4; r += '?'; } else r += t[i] == 'n' ? '\n' : t[i] == 't' ? '\t' : t[i]; } else r += t[i]; }
    if (i >= t.size()) bad(); ++i; return r; }
  static Json val(const std::string& t, size_t& i, int depth) {
    ws(t, i); if (i >= t.size() || depth > 32) bad(); Json j; char c = t[i];
    if (c == '{') { j.k = Obj; ++i; ws(t, i); if (i < t.size() && t[i] == '}') { ++i; return j; }
      for (;;) { ws(t, i); if (i >= t.size()) bad(); auto key = str(t, i); ws(t, i); if (i >= t.size() || t[i++] != ':') bad(); j.o.emplace_back(key, val(t, i, depth+1)); ws(t, i); if (i >= t.size()) bad(); if (t[i] == ',') { ++i; continue; } if (t[i++] == '}') return j; bad(); } }
    if (c == '[') { j.k = Arr; ++i; ws(t, i); if (i < t.size() && t[i] == ']') { ++i; return j; }
      for (;;) { j.a.push_back(val(t, i, depth+1)); ws(t, i); if (i >= t.size()) bad(); if (t[i] == ',') { ++i; continue; } if (t[i++] == ']') return j; bad(); } }
    if (c == '"') { j.k = Str; j.s = str(t, i); return j; }
    if (!t.compare(i, 4, "true")) { i += 4; j.k = Bool; j.n = 1; return j; } if (!t.compare(i, 5, "false")) { i += 5; j.k = Bool; return j; } if (!t.compare(i, 4, "null")) { i += 4; return j; }
    const char* b = t.c_str() + i; char* e; j.n = std::strtod(b, &e); if (e == b) bad(); i += e - b; j.k = Num; return j; }
};
// ---------------------------------------------------------------- maths
struct V3 { double x = 0, y = 0, z = 0; };
inline V3 operator+(V3 a, V3 b) { return {a.x+b.x, a.y+b.y, a.z+b.z}; } inline V3 operator-(V3 a, V3 b) { return {a.x-b.x, a.y-b.y, a.z-b.z}; }
inline V3 operator*(V3 a, double s) { return {a.x*s, a.y*s, a.z*s}; } inline V3 operator*(V3 a, V3 b) { return {a.x*b.x, a.y*b.y, a.z*b.z}; }
inline double dot(V3 a, V3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; } inline double len(V3 a) { return std::sqrt(dot(a, a)); } inline V3 cross(V3 a, V3 b) { return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x}; }
struct M3 { double m[3][3] = {{1,0,0},{0,1,0},{0,0,1}}; };
inline M3 operator*(const M3& a, const M3& b) { M3 r; for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) r.m[i][j] = a.m[i][0]*b.m[0][j] + a.m[i][1]*b.m[1][j] + a.m[i][2]*b.m[2][j]; return r; }
inline V3 operator*(const M3& a, V3 v) { return {a.m[0][0]*v.x+a.m[0][1]*v.y+a.m[0][2]*v.z, a.m[1][0]*v.x+a.m[1][1]*v.y+a.m[1][2]*v.z, a.m[2][0]*v.x+a.m[2][1]*v.y+a.m[2][2]*v.z}; }
inline M3 tr(const M3& a) { M3 r; for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) r.m[i][j] = a.m[j][i]; return r; }
inline M3 axis(int i, double d) { double c = std::cos(d*PI/180), s = std::sin(d*PI/180); M3 r; int j = (i+1)%3, k = (i+2)%3; r.m[j][j] = r.m[k][k] = c; r.m[j][k] = -s; r.m[k][j] = s; return r; }
inline M3 rx(double d) { return axis(0, d); } inline M3 ry(double d) { return axis(1, d); } inline M3 rz(double d) { return axis(2, d); } inline M3 euler(double y, double p, double r) { return ry(y)*rx(p)*rz(r); }
inline M3 arc(V3 a, V3 b) { a = a*(1/(len(a)+1e-9)); b = b*(1/(len(b)+1e-9)); V3 v = cross(a, b); double c = dot(a, b); M3 r;
  if (c < -0.9999) { V3 p = cross(a, {1,0,0}); if (dot(p, p) <= 1e-6) p = cross(a, {0,0,1}); p = p*(1/len(p)); double q[3] = {p.x, p.y, p.z}; for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) r.m[i][j] = 2*q[i]*q[j] - (i == j); return r; }
  M3 k; double K[3][3] = {{0,-v.z,v.y},{v.z,0,-v.x},{-v.y,v.x,0}}; for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) k.m[i][j] = K[i][j]; M3 kk = k*k; for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) r.m[i][j] += K[i][j] + kk.m[i][j]/(1+c); return r; }
using Quat = std::array<double, 4>;  // xyzw
inline Quat quat(const M3& M) { auto& m = M.m; double t = m[0][0]+m[1][1]+m[2][2]; Quat q;
  if (t > 0) { double s = std::sqrt(t+1)*2; q = {(m[2][1]-m[1][2])/s, (m[0][2]-m[2][0])/s, (m[1][0]-m[0][1])/s, s/4}; }
  else { int i = m[0][0] >= m[1][1] ? (m[0][0] >= m[2][2] ? 0 : 2) : (m[1][1] >= m[2][2] ? 1 : 2), j = (i+1)%3, k = (i+2)%3; double s = std::sqrt(std::max(m[i][i]-m[j][j]-m[k][k]+1, 1e-12))*2; q[3] = (m[k][j]-m[j][k])/s; q[i] = s/4; q[j] = (m[j][i]+m[i][j])/s; q[k] = (m[k][i]+m[i][k])/s; }
  double n = std::sqrt(q[0]*q[0]+q[1]*q[1]+q[2]*q[2]+q[3]*q[3]); for (auto& x : q) x /= n; return q; }
inline M3 mat(Quat q) { double n = std::sqrt(q[0]*q[0]+q[1]*q[1]+q[2]*q[2]+q[3]*q[3]), x = q[0]/n, y = q[1]/n, z = q[2]/n, w = q[3]/n; M3 r; double K[3][3] = {{1-2*(y*y+z*z),2*(x*y-z*w),2*(x*z+y*w)},{2*(x*y+z*w),1-2*(x*x+z*z),2*(y*z-x*w)},{2*(x*z-y*w),2*(y*z+x*w),1-2*(x*x+y*y)}}; for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) r.m[i][j] = K[i][j]; return r; }
inline double clip(double x, double a, double b) { return std::min(std::max(x, a), b); } inline double smooth(double x) { x = clip(x, 0, 1); return x*x*(3-2*x); }
inline std::pair<V3, V3> two_bone(V3 a, V3 t, double l1, double l2, V3 pole, double st) { V3 d = t - a; double L = len(d) + 1e-9; V3 u = d*(1/L); double s = clip(L/((l1+l2)*.995), 1, st); l1 *= s; l2 *= s; L = clip(L, std::fabs(l1-l2)+1e-4, (l1+l2)*.9999);
  double x = (l1*l1-l2*l2+L*L)/(2*L), h = std::sqrt(std::max(l1*l1-x*x, 0.)); V3 p = pole - u*dot(pole, u); p = p*(1/(len(p)+1e-9)); return {a + u*x + p*h, a + u*L}; }
// ---------------------------------------------------------------- data
using Vec = std::vector<double>;
struct Key { double t; Vec v; }; struct Ev { double a, b, x; };
struct Action { double dur = 0; std::vector<Key> keys; std::vector<Ev> hop, spin; };
struct Emotion { std::vector<std::pair<int, double>> pose; std::vector<std::string> fidgets; double e0 = 1, e1 = 2; };
struct Data {
  std::vector<std::string> names; std::map<std::string, int> ix; Vec def, lo, hi, f, z, r; std::map<std::string, Action> act; std::map<std::string, Emotion> emo;
  int I(const std::string& n) const { auto i = ix.find(n); if (i == ix.end()) throw std::runtime_error("unknown control " + n); return i->second; }
  Vec vec(const Json& o) const { Vec v(names.size()); for (auto& p : o.o) if (p.first != "t") v[I(p.first)] = p.second.n; return v; }
  static std::shared_ptr<Data> parse(const std::string& t) { auto d = std::make_shared<Data>(); Json j = Json::parse(t); auto& C = j.at("controls"); auto& S = C.at("_springs");
    for (auto& p : C.at("controls").o) { d->ix[p.first] = (int)d->names.size(); d->names.push_back(p.first); auto& c = p.second; d->def.push_back(c.at("default").n); d->lo.push_back(c.at("min").n); d->hi.push_back(c.at("max").n); auto& s = S.at(c.at("spring").s); d->f.push_back(s.a[0].n); d->z.push_back(s.a[1].n); d->r.push_back(s.a[2].n); }
    for (auto& p : j.at("actions").o) { Action a; a.dur = p.second.at("dur").n; for (auto& k : p.second.at("keys").a) a.keys.push_back({k.a[0].n, d->vec(k.a[1])}); for (auto* n : {"hop", "spin"}) if (auto* q = p.second.find(n)) for (auto& e : q->a) (n[0] == 'h' ? a.hop : a.spin).push_back({e.a[0].n, e.a[1].n, e.a[2].n}); d->act[p.first] = a; }
    for (auto& p : j.at("emotions").o) { Emotion e; for (auto& q : p.second.at("pose").o) e.pose.push_back({d->I(q.first), q.second.n}); for (auto& q : p.second.at("fidgets").a) e.fidgets.push_back(q.s); e.e0 = p.second.at("every").a[0].n; e.e1 = p.second.at("every").a[1].n; d->emo[p.first] = e; } return d; }
  static std::string read(const std::string& f) { std::ifstream i(f, std::ios::binary); if (!i) throw std::runtime_error("cannot open " + f); std::stringstream s; s << i.rdbuf(); return s.str(); }
  static std::shared_ptr<Data> load(const std::string& f) { return parse(read(f)); }
};
struct Rig { std::vector<std::string> names; std::vector<int> parent; std::vector<V3> rest, off; std::map<std::string, int> ix; std::vector<std::pair<int, V3>> support; double body, hr, paw_r, seat_y, tail_r, tr[3]; int ear;
  int I(const std::string& n) const { return ix.at(n); }
  static Rig parse(const std::string& t) { Json j = Json::parse(t); Rig g; auto& s = j.at("species"); g.body = s.at("body").n; g.hr = s.at("head_r").n; g.tail_r = s.at("tail").at("r").n; g.paw_r = j.at("paw_r").n; g.seat_y = j.at("seat_y").n; auto k = s.at("ear").at("kind").s; g.ear = k == "long" ? 0 : k == "round" ? 1 : 2; for (int i = 0; i < 3; ++i) g.tr[i] = j.at("torso_r").a[i].n;
    for (auto& q : j.at("joints").a) { g.ix[q.a[0].s] = (int)g.names.size(); g.names.push_back(q.a[0].s); g.parent.push_back(q.a[1].k == Json::Str ? g.ix.at(q.a[1].s) : -1); V3 p{q.a[2].a[0].n, q.a[2].a[1].n, q.a[2].a[2].n}; g.rest.push_back(p); g.off.push_back(g.parent.back() < 0 ? p : p - g.rest[g.parent.back()]); }
    for (auto& q : j.at("support").a) g.support.push_back({g.ix.at(q.a[0].s), {q.a[1].n, q.a[2].n, q.a[3].n}});
    return g; } };
struct Joint { float t[3], r[4], s[3]; };
// ---------------------------------------------------------------- runtime
class Runtime {
  struct Clip { Action a; double at, sp, k; double end() const { return at + a.dur/sp; }
    bool eval(double t, Vec& x, double& hop, double& spin) const { double u = (t-at)*sp; if (u < 0 || u > a.dur) return false; auto& K = a.keys; size_t n = K.size(), i = 0; if (u <= K[0].t) add(x, K[0].v, K[0].v, 0); else { while (i+1 < n && u >= K[i+1].t) ++i; if (i+1 >= n) add(x, K[n-1].v, K[n-1].v, 0); else add(x, K[i].v, K[i+1].v, smooth((u-K[i].t)/std::max(K[i+1].t-K[i].t, 1e-6))); }
      for (auto& e : a.hop) if (e.a < u && u < e.b) { double q = (u-e.a)/(e.b-e.a); hop += 4*e.x*k*q*(1-q); } for (auto& e : a.spin) spin += e.x*smooth((u-e.a)/(e.b-e.a)); return true; }
    void add(Vec& x, const Vec& a0, const Vec& b0, double w) const { for (size_t i = 0; i < x.size(); ++i) x[i] += (a0[i] + (b0[i]-a0[i])*w)*k; } };
  std::shared_ptr<Data> D; Rig g; Vec k1, k2, k3, y, v, px, base; uint32_t rng; double t = 0, acc = 0, breath = 0, wag = 0, rub = 0, step = 0, blink_at = 1, blink = -1, hop = 0, hop_res = 0, spin = 0, spin_res = 0, ear[4] = {}, tail[4] = {}, prev_h = 0, prev_v = 0, energy = .5, t0 = 0, next_fid = 0, period = 0, script_end = 0, duration = 0; bool has_prev = false, has_fid = false; Emotion em; std::vector<Clip> clips; Clip fid; std::vector<Joint> out;
  double rnd() { rng = rng*1664525u + 1013904223u; return rng/4294967296.0; } double uni(double a, double b) { return a + (b-a)*rnd(); } double c(const char* n) const { return y[D->I(n)]; }
 public:
  Runtime(std::shared_ptr<Data> d, Rig r, uint32_t seed = 0) : D(std::move(d)), g(std::move(r)), rng(seed*2654435761u + 1013904223u) { size_t n = D->names.size(); y = px = D->def; v.assign(n, 0); for (size_t i = 0; i < n; ++i) { double w = 2*PI*D->f[i]; k1.push_back(D->z[i]/(PI*D->f[i])); k2.push_back(1/(w*w)); k3.push_back(D->r[i]*D->z[i]/w); } out.resize(g.names.size()); play("{\"emotion\":\"neutral\"}"); }
  const Rig& rig() const { return g; } double time() const { return t; } bool done() const { return t - t0 >= std::max(duration, script_end); }
  void play(const std::string& js) { Json s = Json::parse(js); std::string en = s.find("emotion") ? s.at("emotion").s : "neutral"; auto it = D->emo.find(en); if (it == D->emo.end()) throw std::runtime_error("unknown emotion " + en);
    std::vector<Clip> nc; double E = s.num("energy", .5), sp = .75 + .5*E, am = .7 + .6*E, at = .35;
    if (auto* ph = s.find("phases")) for (auto& p : ph->a) { std::string n = p.at("do").s; bool cu = n == "custom"; Action a; if (cu) { for (auto& k : p.at("keys").a) a.keys.push_back({k.at("t").n, D->vec(k)}); if (a.keys.empty()) throw std::runtime_error("custom without keys"); a.dur = a.keys.back().t; } else { auto q = D->act.find(n); if (q == D->act.end()) throw std::runtime_error("unknown action " + n); a = q->second; }
      int rep = std::min((int)p.num("repeat", 1), 12); for (int i = 0; i < rep; ++i) { if (!i) at = p.num("at", at); Clip k{a, at, cu ? 1. : sp, (cu ? 1. : am)*p.num("amount", 1)}; nc.push_back(k); at = k.end() + .1; } }
    Vec nb = D->def; double K = s.num("intensity", 1); for (auto& p : it->second.pose) nb[p.first] = D->def[p.first] + (p.second - D->def[p.first])*K; if (auto* o = s.find("overrides")) for (auto& p : o->o) nb[D->I(p.first)] = p.second.n;
    hop_res = hop; spin_res = std::fmod(std::fmod(spin+180, 360)+360, 360) - 180; hop = spin = 0; em = it->second; base = nb; clips = nc; energy = E; t0 = t; has_fid = false; duration = s.num("duration", 0); auto* lp = s.find("loop"); script_end = 0; for (auto& k : clips) script_end = std::max(script_end, k.end()); next_fid = script_end + uni(.3, 1); period = lp && lp->n && !clips.empty() ? std::max(duration, script_end+.4) : 0; }
  const std::vector<Joint>& update(double dt) { acc += dt; while (acc >= 1/120. - 1e-9) { tick(1/120.); acc -= 1/120.; } pose(); return out; }
 private:
  void tick(double dt) { t += dt; double T = t - t0, tl = period > 0 ? std::fmod(T, period) : T; Vec x = base; double h = 0, s = 0; for (auto& k : clips) k.eval(tl, x, h, s);
    if (period <= 0 && T > next_fid) { int i = (int)(rnd()*em.fidgets.size()); double a = uni(.85, 1.1)*(.8+.4*energy), b = uni(.7, 1); fid = Clip{D->act.at(em.fidgets[i]), T, a, b}; has_fid = true; next_fid = fid.end() + uni(em.e0, em.e1); } if (has_fid) fid.eval(T, x, h, s);
    x[D->I("gaze_x")] += .12*std::sin(t*1.7)*std::sin(t*.53); x[D->I("head_yaw")] += 1.5*std::sin(t*.71); x[D->I("head_roll")] += 1.2*std::sin(t*.47+1);
    for (size_t i = 0; i < x.size(); ++i) { double q = clip(x[i], D->lo[i], D->hi[i]), xd = (q-px[i])/dt; px[i] = q; double K = std::max(k2[i], std::max(dt*dt/2 + dt*k1[i]/2, dt*k1[i])); y[i] += dt*v[i]; v[i] += dt*(q + k3[i]*xd - y[i] - k1[i]*v[i])/K; }
    double e = std::exp(-9*dt); hop_res *= e; spin_res *= e; hop = h; spin = s; breath += dt*std::max(c("breath_rate"), .05)*2*PI; wag += dt*2*PI*(2.2+2.2*energy); rub += dt*2*PI*.8; step += dt*2*PI*2.6;
    if (blink < 0 && t > blink_at) blink = 0; if (blink >= 0) { blink += dt; if (blink > .2) { blink = -1; blink_at = t + (rnd() < .15 ? .25 : uni(1.6, 4.5)); } }
    double hy_ = v[D->I("head_yaw")], hp_ = v[D->I("head_pitch")], hr_ = v[D->I("head_roll")], hh = hop + hop_res + c("body_y"), vy = has_prev ? (hh-prev_h)/dt : 0; prev_h = hh; has_prev = true; prev_v = vy;
    auto sp = [&](double* st, double w, double z, double d0, double d1) { double d[2] = {clip(d0, -45, 45), clip(d1, -45, 45)}; for (int i = 0; i < 2; ++i) { double a = w*w*(d[i]-st[i]) - 2*z*w*st[2+i]; st[2+i] += a*dt; } for (int i = 0; i < 2; ++i) st[i] += st[2+i]*dt; };
    sp(ear, 15, .28, -45*vy - .10*hp_, .05*hy_ + .08*hr_); sp(tail, 17, .3, -30*vy, -.03*hy_); }
  void pose() { const double b = g.body, hr = g.hr; const size_t N = g.names.size(); std::vector<M3> W(N); std::vector<V3> P(N), S(N, V3{1,1,1}); auto I = [&](const std::string& n) { return g.I(n); }; auto O = [&](const std::string& n) { return g.off[g.I(n)]; }; auto R0 = [&](const std::string& n) { return g.rest[g.I(n)]; };
    double sit = clip(c("sit"), 0, 1.05), lie = clip(c("lie"), 0, 1), down = std::min(std::max(sit, lie), 1.), br = std::sin(breath), bd = c("breath_depth")*(.6+.4*down), tr0 = c("tremble")*std::sin(t*71)*.0011, tr1 = c("tremble")*std::sin(t*83+1)*.0011, belly = c("belly");
    int hips = I("hips"), chest = I("chest"), hs = I("hips_skin"), be = I("belly"), cs = I("chest_skin"), neck = I("neck"), head = I("head");
    W[hips] = sit < .5 ? rx(-72*sit + c("lean"))*rz(c("body_roll")*(1-sit)) : rz(-c("body_roll")*.6)*rx(-72*sit + c("lean")); W[chest] = W[hips]*rx(c("slump")*(1-.5*(1-sit)));
    double sq = c("squash"), up = 1+sq, side = 1/std::sqrt(std::max(up, .3)), fat = 1+.36*belly; V3 ax = V3{side,up,side}*(1-sit) + V3{side,side,up}*sit; S[hs] = ax; S[be] = ax*V3{fat*(1+.045*bd*br), fat*(1+.075*bd*br), 1+.12*belly}; S[cs] = ax*(1+.035*bd*std::sin(breath-.6));
    V3 Lc = W[hips]*O("chest")*(1+sq*.6), bo{0, -.020*b*belly, 0}; double lo = 1e9; for (auto& q : g.support) { bool ch = q.first == cs; const M3& w = ch ? W[chest] : W[hips]; V3 p = (ch ? Lc : V3{}) + w*(g.off[q.first] + (q.first == be ? bo : V3{})) + w*(S[q.first]*q.second); lo = std::min(lo, p.y); }
    double stand = g.rest[hips].y*(1+sq*.7) + c("body_y"); P[hips] = {tr0, std::max(stand*(1-down) - lo*down, .002-lo) + .003*down + .001*br*bd, g.rest[hips].z*(1-.4*sit)}; W[hs] = W[be] = W[hips]; P[hs] = P[hips] + W[hips]*g.off[hs]; P[be] = P[hips] + W[hips]*g.off[be] + W[hips]*bo; P[chest] = P[hips] + Lc; P[cs] = P[chest]; W[cs] = W[chest];
    double inh = .35*(c("lean") + c("slump")*.6), hp = c("head_pitch") + inh*.6 + 1.2*bd*br; W[neck] = euler(c("head_yaw")*.4, hp*.5 + (-72*sit)*.10, c("head_roll")*.4); W[head] = euler(c("head_yaw"), hp, c("head_roll")); P[neck] = P[chest] + W[chest]*g.off[neck]*(1+sq*.5); P[head] = P[neck] + W[neck]*g.off[head] + V3{tr1, -.012*lie, .012*lie};
    auto H = [&](const std::string& n, V3 d) { return P[head] + W[head]*(O(n) + d); }; double bl = blink < 0 ? 0 : std::sin(PI*std::min(blink/.2, 1.)), eo = clip(c("eye_open")*(1-bl), .09, 1.25);
    for (int q = 0; q < 2; ++q) { std::string s = q ? "R" : "L"; double x = q ? -1 : 1, gx = clip(c("gaze_x"), -1.2, 1.2), gy = clip(c("gaze_y"), -1.2, 1.2), ba = c("brow_angle"), mo = c("mouth"); int e = I("eye_"+s), gl = I("glint_"+s), bw = I("brow_"+s), ck = I("cheek_"+s), mc = I("mouth_"+s), e1 = I("ear1_"+s), e2 = I("ear2_"+s);
      P[e] = H("eye_"+s, {gx*hr*.055, gy*hr*.045 - (1-std::min(eo, 1.))*hr*.02, -std::fabs(gx)*hr*.012 - x*gx*hr*.02}); W[e] = W[head]; S[e] = {1+.10*(1-std::min(eo, 1.)), eo, 1}; P[gl] = P[e]; W[gl] = W[head]; double gs = clip((eo-.22)/.35, .02, 1); S[gl] = {gs, gs, gs};
      P[bw] = H("brow_"+s, {-x*std::max(ba, 0.)*hr*.05, c("brow_raise")*hr*.10 - (1-std::min(c("eye_open"), 1.))*hr*.10, .001}); W[bw] = W[head]*rz(x*32*ba); P[ck] = H("cheek_"+s, {}); W[ck] = W[head]; double cp = 1+.24*c("cheek_puff"); S[ck] = {cp, cp, cp}; P[mc] = H("mouth_"+s, {-x*hr*.03*std::fabs(mo), mo*hr*.135, 0}); W[mc] = W[head];
      double d = ear[0], sw = ear[1], lift = c("ear_lift"), droop = g.ear == 0 ? 62 : 58, ang, sgn; M3 EB = W[head]; if (g.ear == 2) { sgn = x*.5; ang = std::max(lift, 0.)*24 + std::fabs(d)*.8; EB = euler(c("head_yaw"), hp*.25, c("head_roll")*.35); } else { sgn = -x; ang = (lift < 0 ? -lift*droop : -std::fabs(lift)*8) - d*(g.ear != 1 ? .7 : .25); }
      W[e1] = EB*rz(sgn*ang*.6 + sw*.4)*rx(-.25*d); W[e2] = W[e1]*rz(sgn*ang*.7 + sw*.6)*rx((lift < 0 && g.ear != 2 ? 18 : 0)*std::fabs(lift) - .3*d); P[e1] = H("ear1_"+s, {}); P[e2] = P[e1] + W[e1]*g.off[e2]; }
    int m = I("mouth"), mo_ = I("mouth_open"); P[m] = H("mouth", {0, -c("mouth")*hr*.035, 0}); W[m] = W[head]; double mo = clip(c("mouth_open"), 0, 1); P[mo_] = H("mouth_open", {0, 0, .001 - (mo < .04 ? .02 : 0)}); W[mo_] = W[head]; S[mo_] = {.35+.65*mo, std::max(mo, .02), std::max(mo, .05)};
    int t1 = I("tail1"), t2 = I("tail2"); double wa = std::sin(wag)*c("tail_wag")*38, wb = std::sin(wag-.9)*c("tail_wag")*30, tl = c("tail_lift"); W[t1] = W[hips]*ry(wa+tail[1])*rx(38*tl*(1-sit) + (82+8*tl)*sit - .5*tail[0]); P[t1] = P[hips] + W[hips]*g.off[t1]; P[t1].y = std::max(P[t1].y, g.tail_r*1.05); W[t2] = W[t1]*euler(wb, 14*tl - .7*tail[0], 0); P[t2] = P[t1] + W[t1]*g.off[t2]; P[t2].y = std::max(P[t2].y, g.tail_r*1.05);
    double turnv = clip(std::fabs(v[D->I("turn")])/60, 0, 1)*(1-down), air = clip((hop+hop_res)/.05, 0, 1), py = R0("paw_HL").y, brd = g.tr[1]*(1+.36*belly); V3 bc = P[be];
    for (int q = 0; q < 2; ++q) for (int l = 0; l < 2; ++l) { std::string s = q ? "R" : "L", k = std::string(l ? "H" : "F") + s; double x = q ? -1 : 1, ph = step + (x > 0 ? 0 : PI); int par = l ? hips : chest, u = I("up_"+k), lw = I("lo_"+k), pw = I("paw_"+k); V3 a = P[par] + W[par]*g.off[u], rp = g.rest[pw]; double shuf = turnv*std::max(0., std::sin(ph + (l ? PI : 0)))*.022;
      V3 f = rp + V3{tr0, shuf + air*.012, l ? -air*.018 : air*.014}; if (!l) f = f + V3{0,.055,.045}*clip(c(q ? "paw_lift_R" : "paw_lift_L"), 0, 1); V3 pole = l ? V3{0,0,1} : V3{x*.2,0,-1}, Q, ql; double tapR = 0;
      if (l) { double tap = c("foot_tap")*(x > 0 ? 1 : 0); Q = {x*(.088*b + .010*belly), g.seat_y, P[hips].z + .128*b}; tapR = -78 + 26*tap; pole = pole*(1-down) + V3{x*.7,.6,.2}*down; ql = {x*.10*b, py, rp.z - .030*b}; }
      else { Q = a + V3{x*.034,-.062,.046}*b; V3 fr = bc + V3{x*.036*b, .012, brd*.98}; double rb = c("belly_rub")*c("arm_belly"); fr = fr + V3{std::sin(rub)*.016, std::cos(rub)*.014*x, -.002}*rb; V3 cr = P[chest] + V3{-x*.012*b, -.030*b + x*.012*b, .096*b + (x > 0 ? .012 : 0)}, ey = P[I("eye_"+s)] + W[head]*V3{x*.010,-.016,.026}; double ux = clip(c(q ? "arm_up_R" : "arm_up_L"), 0, 1); V3 uu = a + V3{x*(.085-.02*ux),.075,.035}*b;
        auto mixin = [&](double w, V3 T) { Q = Q + (T-Q)*clip(w, 0, 1.05); }; mixin(c("arm_belly"), fr); mixin(c("arm_cross"), cr); mixin(ux, uu); mixin(c("arm_eyes"), ey); if (c("arm_eyes") < .3) { V3 dv = Q - bc; double n = len(dv), mn = brd + g.paw_r*.55; if (n < mn) Q = bc + dv*(mn/(n+1e-9)); } ql = {x*.075*b, py, rp.z + .040*b}; }
      V3 T = f*(1-down) + (Q*sit + ql*lie)*(down/std::max(sit+lie, 1e-6)); T.y = std::max(T.y, py*(1-.1*down)); auto r = two_bone(a, T, len(g.off[lw]), len(g.off[pw]), pole, !l && c("arm_eyes") > .2 ? 1.75 : 1.4); P[u] = a; P[lw] = r.first; P[pw] = r.second; W[u] = arc(g.off[lw], r.first - a); W[lw] = arc(g.off[pw], r.second - r.first);
      if (l) W[pw] = ry(x*14*sit)*rx(tapR*sit); else { M3 pr = arc({0,-1,0}, r.second - r.first); W[pw] = sit > .5 ? pr : M3{}; if (sit > .02 && sit < .98) { Quat A = quat(M3{}), B = quat(pr); double d = 0; for (int i = 0; i < 4; ++i) d += A[i]*B[i]; for (int i = 0; i < 4; ++i) A[i] = A[i]*(1-sit) + (d < 0 ? -B[i] : B[i])*sit; W[pw] = mat(A); } } }
    for (size_t i = 0; i < N; ++i) { V3 T, s{1,1,1}; Quat r; int p = g.parent[i]; if (p < 0) { T = {0, hop+hop_res, 0}; r = quat(ry(c("turn") + spin + spin_res)); } else { M3 inv = tr(W[p]); T = inv*(P[i]-P[p]); r = quat(inv*W[i]); s = {clip(S[i].x,.02,3), clip(S[i].y,.02,3), clip(S[i].z,.02,3)}; } out[i] = {{(float)T.x,(float)T.y,(float)T.z},{(float)r[0],(float)r[1],(float)r[2],(float)r[3]},{(float)s.x,(float)s.y,(float)s.z}}; } }
};
}  // namespace plush
