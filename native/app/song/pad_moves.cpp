// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "song/pad_moves.h"

#include <algorithm>
#include <cmath>

#include "song/hands.h"
#include "song/knobs.h"
#include "song/shape.h"

namespace fn::song {
using fm::Value;
namespace {
constexpr double kEdge = 1e-3;  // beats: the lane steps back to what it was this far outside a move
}

std::vector<Pt> padLane(std::vector<Pt> lane, const std::vector<PadMove>& moves, double from, double to) {
  size_t i = 0;
  while (i < moves.size()) {
    size_t e = i + 1;  // one stretch: until the pads rest, or the song jumps
    while (e < moves.size() && moves[e].kind != al::ModTape::START && moves[e].b >= moves[e - 1].b && moves[e - 1].kind != al::ModTape::END) ++e;
    std::vector<Pt> P;
    auto put = [&](double b, double v) { Pt p; p.b = b; p.v = std::clamp(v, 0.0, 1.0); P.push_back(p); };
    for (size_t k = i; k < e; ++k) {
      const PadMove& m = moves[k];
      const bool in = m.b >= from && m.b <= to;
      if (k > i) {  // cut where the take begins or ends
        const PadMove& o = moves[k - 1];
        auto at = [&](double b) { return m.b > o.b ? o.v + (m.v - o.v) * (b - o.b) / (m.b - o.b) : m.v; };
        if (o.b < from && m.b > from) put(from, at(from));
        if (o.b < to && m.b > to) put(to, at(to));
      }
      if (in) put(m.b, m.v);
    }
    if (!P.empty()) {
      const double a = std::max(0.0, P.front().b - kEdge), z = P.back().b + kEdge;
      const double v0 = ptsAt(lane, a, moves[i].base), v1 = ptsAt(lane, z, moves[e - 1].base);
      P = fitPts(P, -1e9, 1e9, .004);
      if (a < P.front().b) { Pt p; p.b = a; p.v = v0; P.insert(P.begin(), p); }
      Pt p; p.b = z; p.v = v1;
      // the old line goes on behind it with the shape it had there
      for (const Pt& o : lane) if (o.b <= z) { p.s = o.s; p.c = 0; }
      if (p.s != "h") p.s.clear();
      P.push_back(p);
      std::vector<Pt> q;
      for (const Pt& o : lane) if (o.b < a) q.push_back(o);
      q.insert(q.end(), P.begin(), P.end());
      for (const Pt& o : lane) if (o.b > z) q.push_back(o);
      lane = std::move(q);
    }
    i = e;
  }
  return lane;
}

void PadMoves::find(const Song& s, bool first) {
  const Value T = s.value().get("tracks");
  for (size_t t = 0; t < T.size(); ++t) {
    if (fWhich && !fWhich((int)t)) continue;
    const Value M = T.at(t).get("mods");
    for (size_t i = 0; i < M.size(); ++i) {
      const Value m = M.at(i), p = m.get("p").get("pads"), R = m.get("routes");
      if (m.get("type").str() != "hands" || modOff(m) || !p.isBool() || !p.boolean()) continue;
      for (size_t r = 0; r < R.size(); ++r) {
        const std::string name = handsWatch(std::string(R.at(r).get("pid").str()), std::string(m.get("id").str()));
        if (fKnobs.count(name)) continue;
        auto w = al::modWatch(name, false);
        const al::ModTape* tape = w ? w->tape.load(std::memory_order_acquire) : nullptr;
        if (!tape) continue;
        Knob k;
        k.at = first ? tape->w.load(std::memory_order_acquire) : 0;
        if (first && k.at) {  // moved already: where it stands belongs to the take
          PadMove m;
          uint64_t at = k.at - 1;
          if (tape->read(at, m) && at == k.at && m.kind != al::ModTape::END) { k.got.push_back(m); k.carried = true; }
        }
        k.w = std::move(w);
        fKnobs[name] = std::move(k);
      }
    }
  }
}

void PadMoves::start(const Song& s, double at, Which which) {
  drop();
  fFrom = fNow = at;
  fWhich = std::move(which);
  fOn = true;
  find(s, true);
}

void PadMoves::look(const Song& s, double now) {
  if (!fOn) return;
  if (std::isfinite(now)) fNow = now;
  find(s, false);
  for (auto& [name, k] : fKnobs) {
    PadMove m;
    while (k.w->tape.load(std::memory_order_acquire)->read(k.at, m)) k.got.push_back(m);
  }
}

int PadMoves::keep(Song& s, const Until& u, bool along) {
  if (!fOn) return 0;
  look(s, NAN);
  int n = 0;
  for (auto& [name, k] : fKnobs) {
    const std::string pid = name.substr(0, name.rfind('#'));
    const int ti = s.trackIndex(pidTrack(pid));
    std::vector<PadMove> got = std::exchange(k.got, {});
    if (!u.all) {  // the stretch that goes on stays whole for the next time
      size_t n = got.size();
      if (n && got[n - 1].kind != al::ModTape::END) for (--n; n && got[n].kind != al::ModTape::START; --n) {}
      k.got.assign(got.begin() + (long)n, got.end());
      got.resize(n);
      if (!n) continue;
    }
    if (std::exchange(k.carried, false) && !got.empty()) {
      PadMove& m = got[0];
      const bool runs = m.b <= fFrom && (got.size() > 1 ? got[1].kind != al::ModTape::START && got[1].b >= fFrom : fNow > fFrom);
      if (!runs) got.erase(got.begin());
      else {
        if (got.size() > 1 && got[1].b > m.b) m.v += (got[1].v - m.v) * (fFrom - m.b) / (got[1].b - m.b);
        m.b = fFrom;
      }
    }
    if (u.all) {
    // a track that is worked out ahead has moves nobody heard yet
    const double second = s.tempo.beatOf(s.tempo.secOf(fNow) + 1) - fNow, most = u.loop > 0 ? std::min(second, u.loop / 2) : second;
    bool cut = false;
    while (!got.empty()) {
      double ahead = got.back().b - fNow;
      if (ahead < 0 && u.loop > 0) ahead += u.loop;
      if (ahead <= 1e-9 || ahead > most) break;
      got.pop_back();
      cut = true;
    }
    if (!got.empty() && got.back().kind != al::ModTape::END && fNow > got.back().b && (!cut || fNow - got.back().b < .5)) {  // it stood there until now
      PadMove m = got.back();
      m.b = fNow;
      m.kind = al::ModTape::GOES;
      got.push_back(m);
    }
    }
    if (got.empty() || !findKnob(s.value().get("tracks"), pid)) continue;
    const auto it = s.pauto.find(pid);
    const std::vector<Pt> old = it == s.pauto.end() ? std::vector<Pt>() : it->second, now = padLane(old, got, u.from, u.to);
    if (now.size() == old.size() && std::equal(now.begin(), now.end(), old.begin(), [](const Pt& a, const Pt& b) { return a.b == b.b && a.v == b.v; })) continue;
    const std::string lane = "p:" + pid;
    auto step = [&] { if (along || n) s.amendNext(); };
    step();
    bool did = s.setPoints(ti, lane, "", now, false, "Record automation");
    s.amendNext(false);
    if (!did) continue;
    ++n;
    step(); s.showLane(ti, lane, true); s.amendNext(false);
    if (s.laneOff(pid)) { step(); s.setLaneOff(ti, lane, false); s.amendNext(false); }
  }
  return n;
}

}  // namespace fn::song
