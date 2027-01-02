// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: see song/carry.h.
#include "song/carry.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <tuple>

#include "edits.h"
#include "song/arrange_time.h"
#include "song/shape.h"

namespace fn::song {
using fm::Value;

namespace {
constexpr double kEps = 1e-6;
fm::KeyId K(const char* k) { return fm::key(k); }
Value with(const Value& o, const char* k, Value v) { return fm::objWith(o, K(k), std::move(v)); }
double num(const Value& v, double d = 0) { return v.isNum() && std::isfinite(v.num()) ? v.num() : d; }
bool muted(const Value& c) { const Value m = c.get("mute"); return m.isBool() ? m.boolean() : num(m) != 0; }
double startOf(const Value& c) { return num(c.get("start")); }
double endOf(const Value& c) { return startOf(c) + num(c.get("len")); }

// the notes that are heard in [a, b), as (place from a, pitch, length) in 1/96 beats
using Sig = std::set<std::tuple<long, int, long>>;
Sig notesIn(const std::vector<Value>& clips, double a, double b) {
  Sig out;
  for (const Value& c : clips) {
    const Value ns = c.get("notes");
    if (muted(c) || !ns.isArr() || startOf(c) >= b - kEps || endOf(c) <= a + kEps) continue;
    const double at = startOf(c) - num(c.get("off"));
    for (size_t i = 0; i < ns.size(); ++i) {
      const Value n = ns.at(i);
      const double s = at + num(n.get("s"));
      if (s < std::max(a, startOf(c)) - kEps || s >= std::min(b, endOf(c)) - kEps) continue;
      out.insert({std::lround((s - a) * 96), (int)num(n.get("p"), 60), std::lround(num(n.get("l")) * 96)});
    }
  }
  return out;
}

// the beat where the last sound of [a, b) ends (a: nothing sounds)
double lastSound(const std::vector<Value>& clips, double a, double b) {
  double last = a;
  for (const Value& c : clips) {
    if (muted(c) || startOf(c) >= b - kEps || endOf(c) <= a + kEps) continue;
    const Value ns = c.get("notes");
    if (!ns.isArr()) { last = std::max(last, std::min(b, endOf(c))); continue; }
    const double at = startOf(c) - num(c.get("off"));
    for (size_t i = 0; i < ns.size(); ++i) {
      const Value n = ns.at(i);
      const double s = at + num(n.get("s"));
      if (s < startOf(c) - kEps || s >= std::min(b, endOf(c)) - kEps) continue;
      last = std::max(last, std::min({b, endOf(c), s + num(n.get("l"))}));
    }
  }
  return last;
}

// how much of the track's end repeats: the shortest of 1, 2, 4, 8 bars that is there twice; a part that gets busier keeps
// its last bar (that is the peak of the build); else up to four bars
double unitOf(const std::vector<Value>& clips, double a, double e, double bar) {
  const double room = e - a;
  for (int n : {1, 2, 4, 8}) {
    const double u = n * bar;
    if (u > room + kEps || e - 2 * u < -kEps) break;
    const Sig last = notesIn(clips, e - u, e);
    if (!last.empty() && last == notesIn(clips, e - 2 * u, e - u)) return u;
  }
  if (room >= 2 * bar - kEps && notesIn(clips, e - bar, e).size() > notesIn(clips, e - 2 * bar, e - bar).size()) return bar;
  return std::max(std::min(bar, room), std::min(4 * bar, std::floor(room / bar + kEps) * bar));
}

// an envelope that climbs or falls over the clip would start again in every copy: the copies stay at where it ended.
// One that comes back to where it began (a pump, a wobble) is left alone
Value holdRamps(Value clip) {
  const Value env = clip.get("env");
  const fm::ObjRep* o = env.obj();
  if (!o) return clip;
  const double len = num(clip.get("len"));
  for (uint32_t i = 0; i < o->size(); ++i) {
    const std::vector<Pt> p = pointsOf(o->valAt(i));
    if (p.size() < 2) continue;
    const double first = ptsAt(p, 0, p.front().v), end = ptsAt(p, std::max(0.0, len - 1e-3), p.back().v);
    if (std::fabs(end - first) < 0.08) continue;
    const fm::KeyId key = o->keyAt(i);
    auto flat = [&](const Value& pts) {
      std::vector<Value> r;
      for (size_t k = 0; k < pts.size(); ++k) r.push_back(with(pts.at(k), "v", Value::num(end)));
      return fm::makeArr(std::move(r));
    };
    clip = with(clip, "env", fm::objWith(clip.get("env"), key, flat(o->valAt(i))));
    const Value layers = clip.get("envL");
    if (const fm::ObjRep* lo = layers.obj())
      for (uint32_t j = 0; j < lo->size(); ++j) {
        if (lo->keyAt(j) != key) continue;
        std::vector<Value> ls;
        for (size_t k = 0; k < lo->valAt(j).size(); ++k) { Value l = lo->valAt(j).at(k); ls.push_back(with(l, "pts", flat(l.get("pts")))); }
        clip = with(clip, "envL", fm::objWith(layers, key, fm::makeArr(std::move(ls))));
      }
  }
  return clip;
}

// what began before the repeated part and still sounds where the carry starts (a riser, a drone) has nothing to repeat: it
// is held, its clip grows to `until`. Held::None: the track has no such note. Held::Left: it has one, but its sound is drawn
// over the note's length (the FX synth's note kinds), so a longer note would change the build: nothing is changed
enum class Held { None, On, Left };
bool sweepsItsNote(const Value& inst) {
  if (!inst.isObj() || inst.get("preset").str() != "sfx") return false;
  const std::string k(inst.get("kind").str());
  for (const char* n : {"", "riser", "uplift", "tension", "downer", "dive", "revcrash", "sweep", "vowel", "multi"})
    if (k == n) return true;
  return false;
}
Held holdOn(RangeWork& w, int t, double from, double until) {
  auto held = [&](const Value& c, const Value& n) {
    const double s = startOf(c) - num(c.get("off")) + num(n.get("s"));
    return s >= startOf(c) - kEps && s < from - kEps && s + num(n.get("l")) >= from - 0.25;
  };
  auto sounding = [&](const Value& c) { return !muted(c) && c.get("notes").isArr() && startOf(c) < from - kEps && endOf(c) >= from - 0.25; };
  bool any = false;
  for (const Value& c : w.clips(t))
    for (size_t i = 0; sounding(c) && i < c.get("notes").size(); ++i) any = any || held(c, c.get("notes").at(i));
  if (!any) return Held::None;
  if (sweepsItsNote(w.root.get("tracks").at((size_t)t).get("inst"))) return Held::Left;
  w.clear({from, until, {t}, {}});
  for (Value& c : w.clips(t)) {
    if (!sounding(c)) continue;
    const Value ns = c.get("notes");
    const double at = startOf(c) - num(c.get("off"));
    std::vector<Value> out;
    bool found = false;
    for (size_t i = 0; i < ns.size(); ++i) {
      Value n = ns.at(i);
      const double s = at + num(n.get("s"));
      if (s >= from - kEps) continue;  // it was not heard: a longer clip must not bring it in
      if (held(c, n)) { n = with(n, "l", Value::num(until - s)); found = true; }
      out.push_back(n);
    }
    if (!found) continue;
    c = with(with(c, "notes", fm::makeArr(std::move(out))), "len", Value::num(until - startOf(c)));
    if (c.find("rg")) c = fm::objWithout(fm::objWithout(c, K("rg")), K("rgL"));  // longer than one repeat now
  }
  return Held::On;
}
}  // namespace

double carryUntil(const Song& s, double b) {
  const double bar = s.barBeats(b);
  double best = 0;
  for (const Section& q : s.sections)
    if (!q.side && q.start <= b + bar + kEps && q.start + q.len > b + bar - kEps && (best == 0 || q.start + q.len < best)) best = q.start + q.len;
  return best > b + kEps ? best : b + 8 * bar;
}

bool carryOn(RangeWork& w, const RangeSel& r, double until, bool rise, CarryDone& done) {
  const double a = r.a, b = r.b, bar = w.s.barBeats(std::max(0.0, b - kEps));
  done = {};
  if (b - a < bar - kEps) { done.why = "Mark at least one bar of the build."; return false; }
  if (until <= b + kEps) { done.why = "There is nothing after the marked part to carry into."; return false; }
  done.from = b;
  done.until = until;

  for (int t : r.tracks) {
    const std::vector<Value> was = w.clips(t);
    const double last = lastSound(was, a, b);
    if (last <= a + kEps) continue;  // it does not play in the build: left as it is
    // a silence before the end that the bar before it did not have is the gap of the old drop: the carry starts before it
    double from = b;
    if (b - last >= 1 - kEps && b - bar > a + kEps) {
      const double before = lastSound(was, std::max(a, b - 2 * bar), b - bar);
      if (b - last > (b - bar) - before + 0.5) from = std::max(a, b - bar * std::ceil((b - last) / bar - kEps));
    }
    if (from - a < bar - kEps) from = b;
    const double unit = unitOf(was, a, from, bar);
    if (unit <= kEps) continue;
    if (notesIn(was, from - unit, from).empty()) {
      const Held held = holdOn(w, t, from, until);
      if (held == Held::Left) { ++done.left; continue; }
      if (held == Held::On) {
        done.from = std::min(done.from, from);
        done.gap = done.gap || from < b - kEps;
        ++done.tracks;
        continue;
      }
    }
    const RangeSel source{from - unit, from, {t}, {}};
    RangeData piece = w.take(source);
    if (piece.rows.empty() || piece.rows[0].clips.empty()) continue;
    for (Value& c : piece.rows[0].clips) c = holdRamps(c);
    // one clip over the whole stretch comes as one repeating clip
    const bool chain = piece.rows[0].clips.size() == 1 && std::fabs(startOf(piece.rows[0].clips[0])) < kEps &&
                       std::fabs(num(piece.rows[0].clips[0].get("len")) - unit) < kEps;
    w.clear({from, until, {t}, {}});
    for (double pos = from; pos < until - kEps; pos += unit) {
      RangeData d = piece;
      if (until - pos < unit - kEps)
        d.rows[0].clips = relayClips(d.rows[0].clips, {{0, until - pos, 0, true}});
      w.put(d, pos, 0);
    }
    if (chain) {
      const std::string rg = fm::edits::newId();
      for (Value& c : w.clips(t))
        if (startOf(c) >= from - kEps && startOf(c) < until - kEps) c = with(with(c, "rg", Value::str(rg)), "rgL", Value::num(unit));
    }
    done.from = std::min(done.from, from);
    done.gap = done.gap || from < b - kEps;
    done.unit = std::max(done.unit, unit);
    ++done.tracks;
  }
  for (const std::string& pid : r.pids) {
    const std::vector<Pt> lane = w.lane(pid);
    if (lane.empty()) continue;
    double from = b, end = ptsAt(lane, b - 1e-3, lane.front().v);
    const double earlier = ptsAt(lane, std::max(a, b - bar), end);
    // a volume that drops to silence right before the end is the old gap too
    if (pid.size() > 4 && pid.compare(pid.size() - 4, 4, ":vol") == 0 && end < 0.05 && earlier > 0.1) {
      from = std::max(a, b - bar);
      end = earlier;
    }
    const double back = std::max(a, from - 4 * bar), len = until - from;
    const double slope = from - back > kEps ? (end - ptsAt(lane, back, end)) / (from - back) : 0;
    bool moves = false;
    for (const Pt& p : lane) if (p.b >= from - kEps && p.b <= until + kEps && std::fabs(p.v - end) > 1e-4) moves = true;
    const bool climbs = rise && std::fabs(slope) > 1e-6;
    if (!moves && !climbs && std::fabs(ptsAt(lane, until - 1e-3, end) - end) < 1e-4) continue;  // it stays there anyway
    Pt p;
    std::vector<Pt> hold;
    p.b = 0; p.v = end; hold.push_back(p);
    if (climbs) { p.b = len / 2; p.v = std::clamp(end + slope * len / 2, 0.0, 1.0); hold.push_back(p); }
    p.b = len; hold.push_back(p);
    w.lane(pid) = layLane(lane, hold, len, from, from, until);
    ++done.lanes;
  }
  if (!done.tracks && !done.lanes) {
    done.why = done.left ? "This effect lasts as long as its note, so it was left as it is." : "Nothing plays or moves on the marked rows in this part.";
    return false;
  }
  return true;
}

namespace {
// how many notes of the track start in [a, b)
size_t startsIn(RangeWork& w, int t, double a, double b) { return notesIn(w.clips(t), a, b).size(); }
}  // namespace

bool carryEcho(RangeWork& w, const RangeSel& r, double until) {
  bool any = false;
  for (int t : r.tracks) {
    const std::vector<Value> was = w.clips(t);
    const double e = std::ceil(lastSound(was, r.a, r.b) - 0.01), len = std::min(8.0, until - e);
    if (e <= r.a + 1 || len < 2) continue;
    bool taken = startsIn(w, t, e, e + len) > 0;  // the drop has its own material there: it stays
    for (const Value& c : was) taken = taken || (!muted(c) && !c.get("notes").isArr() && startOf(c) < e + len - kEps && endOf(c) > e + kEps);
    if (taken) continue;
    Value from;
    std::vector<std::pair<double, Value>> last;  // the notes of the last beat: place in it, note
    for (const Value& c : was) {
      const Value ns = c.get("notes");
      if (muted(c) || !ns.isArr()) continue;
      const double at = startOf(c) - num(c.get("off"));
      for (size_t i = 0; i < ns.size(); ++i) {
        const double s = at + num(ns.at(i).get("s"));
        if (s >= std::max(e - 1, startOf(c)) - kEps && s < std::min(e, endOf(c)) - kEps) { last.push_back({s - (e - 1), ns.at(i)}); from = c; }
      }
    }
    if (last.empty()) continue;
    std::vector<Value> notes;
    double level = 1;
    for (int k = 0; k < (int)len; ++k) {
      level *= 0.7;
      for (const auto& [s, n] : last)
        notes.push_back(with(with(n, "s", Value::num(k + s)), "v", Value::num(num(n.get("v"), 0.8) * level)));
    }
    Value c = fm::objWithout(fm::objWithout(fm::objWithout(fm::objWithout(from, K("rg")), K("rgL")), K("env")), K("envL"));
    c = with(with(with(with(c, "id", Value::str(fm::edits::newId())), "start", Value::num(e)), "len", Value::num(len)), "off", Value::num(0));
    w.clips(t).push_back(with(c, "notes", fm::makeArr(std::move(notes))));
    any = true;
  }
  return any;
}

bool carryBack(RangeWork& w, const RangeSel& r, double until) {
  const double bar = w.s.barBeats(std::max(0.0, r.b - kEps));
  const double rest = std::min(4 * bar, std::floor((until - r.b) / bar / 2 + kEps) * bar);
  CarryDone d;
  if (rest < bar - kEps || !carryOn(w, r, until, false, d) || !d.tracks) return false;
  w.clear({r.b, r.b + rest, r.tracks, {}});
  bool back = false;
  for (int t : r.tracks) back = back || startsIn(w, t, r.b + rest, until) > 0;
  return back;
}

bool carryThin(RangeWork& w, const RangeSel& r, double until) {
  CarryDone d;
  if (!carryOn(w, r, until, false, d) || !d.tracks) return false;
  size_t gone = 0;
  for (int t : r.tracks)
    for (Value& c : w.clips(t)) {
      const Value ns = c.get("notes");
      const double at = startOf(c) - num(c.get("off"));
      if (muted(c) || !ns.isArr() || startOf(c) >= until - kEps || endOf(c) <= r.b + kEps) continue;
      std::vector<Value> keep;
      for (size_t i = 0; i < ns.size(); ++i) {
        const Value n = ns.at(i);
        const double s = at + num(n.get("s"));
        if (s < r.b - kEps) { keep.push_back(n); continue; }  // the build stays as it is
        if (std::fabs(s * 2 - std::round(s * 2)) > 0.02) { ++gone; continue; }
        keep.push_back(with(n, "v", Value::num(num(n.get("v"), 0.8) * 0.7)));
      }
      c = with(c, "notes", fm::makeArr(std::move(keep)));
    }
  return gone > 0;  // nothing left out: it would be All The Way again, only softer
}

bool otherWay(RangeWork& w, const RangeSel& r, const std::string& id, const std::set<int>& drums) {
  const double bar = w.s.barBeats(r.a), len = r.b - r.a;
  const double half = std::min(4 * bar, std::floor(len / bar / 2 + kEps) * bar), end = r.b - 1;
  bool changed = false;
  for (int t : r.tracks) {
    if (id == "octave" && drums.count(t)) continue;
    auto heard = [&](const Value& c, double s) { return s >= std::max(r.a, startOf(c)) - kEps && s < std::min(r.b, endOf(c)) - kEps; };
    // the finest grid used here: thinning takes that one out (16ths, else the off-beat 8ths)
    double grid = 1;
    for (const Value& c : w.clips(t)) {
      const Value ns = c.get("notes");
      if (muted(c) || !ns.isArr()) continue;
      for (size_t i = 0; i < ns.size(); ++i) {
        const double s = startOf(c) - num(c.get("off")) + num(ns.at(i).get("s"));
        if (!heard(c, s)) continue;
        if (std::fabs(s * 2 - std::round(s * 2)) > 0.02) grid = 0.5;
        else if (std::fabs(s - std::round(s)) > 0.02 && grid != 0.5) grid = 0.99;
      }
    }
    for (Value& c : w.clips(t)) {
      const Value ns = c.get("notes");
      if (muted(c) || !ns.isArr() || startOf(c) >= r.b - kEps || endOf(c) <= r.a + kEps) continue;
      const double at = startOf(c) - num(c.get("off"));
      std::vector<Value> out;
      bool here = false;
      for (size_t i = 0; i < ns.size(); ++i) {
        Value n = ns.at(i);
        const double s = at + num(n.get("s"));
        if (!heard(c, s)) { out.push_back(n); continue; }
        if (id == "breath" && len >= 2) {
          if (s >= end - kEps) { here = true; continue; }
          if (s + num(n.get("l")) > end + kEps) { n = with(n, "l", Value::num(end - s)); here = true; }
        } else if (id == "back" && half >= bar - kEps) {
          if (s < r.a + half - kEps) { here = true; continue; }
        } else if (id == "thin" && grid < 1) {
          const double step = grid == 0.5 ? 2 : 1;  // keep 8ths, or keep the beats
          if (std::fabs(s * step - std::round(s * step)) > 0.02) { here = true; continue; }
          n = with(n, "v", Value::num(num(n.get("v"), 0.8) * 0.7));
        } else if (id == "swap" && drums.count(t)) {
          // half beats trade places, the same ones every two bars, on every drum; the downbeat stays
          const int h = (int)std::floor(std::fmod(s - r.a, 2 * bar) * 2 + kEps);
          static const int pair[][2] = {{2, 3}, {9, 12}, {14, 15}};
          for (const auto& p : pair) {
            if (h != p[0] && h != p[1]) continue;
            const double to = s + ((h == p[0] ? p[1] : p[0]) - h) * 0.5;
            if (to < std::min(r.b, endOf(c)) - kEps && to >= std::max(r.a, startOf(c)) - kEps) {
              n = with(n, "s", Value::num(num(n.get("s")) + (to - s)));
              here = true;
            }
          }
        } else if (id == "jump" && !drums.count(t)) {
          // a few notes an octave up, the same places every two bars: the same notes, the same speed
          const int h = (int)std::floor(std::fmod(s - r.a, 2 * bar) * 2 + kEps);
          if ((h == 3 || h == 4 || h == 7 || h == 11 || h == 12 || h == 15) && num(n.get("p"), 60) + 12 <= 127) {
            n = with(n, "p", Value::num(num(n.get("p"), 60) + 12));
            here = true;
          }
        } else if (id == "octave" && s >= r.a + len / 2 - kEps && num(n.get("p"), 60) + 12 <= 127) {
          n = with(n, "p", Value::num(num(n.get("p"), 60) + 12));
          here = true;
        }
        out.push_back(n);
      }
      if (!here) continue;
      c = with(c, "notes", fm::makeArr(std::move(out)));
      if (c.find("rg")) c = fm::objWithout(fm::objWithout(c, K("rg")), K("rgL"));  // this copy is its own now
      changed = true;
    }
  }
  return changed;
}

std::string carrySaid(const Song& s, const CarryDone& d, double b, bool rise) {
  const double bar = s.barBeats(b);
  auto n = [](int v, const char* one, const char* more) { return std::to_string(v) + " " + (v == 1 ? one : more); };
  const std::string bars = n((int)std::lround((d.until - b) / bar), "bar", "bars");
  if (!d.tracks)  // only automation was marked
    return n(d.lanes, "knob", "knobs") + (rise ? (d.lanes == 1 ? " keeps moving, then holds" : " keep moving, then hold") : (d.lanes == 1 ? " stays" : " stay") + std::string(" where it ended")) + " for " + bars + ".";
  std::string out = n(d.tracks, "track keeps", "tracks keep") + " going for " + bars;
  if (d.gap) out += ", with no gap before it";
  if (d.lanes) out += ". " + n(d.lanes, "knob", "knobs") + (rise ? (d.lanes == 1 ? " keeps moving, then holds" : " keep moving, then hold") : (d.lanes == 1 ? " stays" : " stay") + std::string(" where the build ended"));
  if (d.left) out += ". " + n(d.left, "effect", "effects") + " left as " + (d.left == 1 ? "it is" : "they are");
  return out + ".";
}

}  // namespace fn::song
