// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: what is played goes straight to the engine (see direct.h).
#include "ctl/direct.h"
#include "engine/core/key_magnet.h"
#include "ctl/ump.h"

namespace fn::ctl {

MidiSystem::MidiSystem() : direct(std::make_shared<DirectNotes>()) {}  // here, so that the small MIDI checks link without the app

using E = song::LiveEvent;

void DirectNotes::say(const std::string& t, const E& e) {
  if (!fSink) return;
  E sent = e;
  if (e.kind == E::On || e.kind == E::FingerOn) sent.take = song::nextTakeAttack();
  fSink(t, sent);
  if (fSaid) fSaid->push_back({t, sent});
}

void DirectNotes::route(Routes r, song::LiveSink sink) {
  std::lock_guard<std::mutex> g(fM);
  for (auto it = fPorts.begin(); it != fPorts.end();) {  // gone or stopped: nothing of it hangs
    if (r.count(it->first)) { ++it; continue; }
    it->second.letHeldGo();
    it->second.letGo();
    it->second.pedalUp();
    it = fPorts.erase(it);
  }
  fSink = std::move(sink);  // now: what was let go still needed the one before
  for (auto& [id, to] : r) {
    Port& p = fPorts[id];
    p.all = this;
    p.player = song::playerId(id);
    const bool channels = p.channels(), names = p.names();
    p.mpe = to.mpe;
    p.r = std::move(to);
    if (channels != p.channels()) { p.letHeldGo(); p.letGo(); }
    else if (names && !p.names()) p.letGo();
  }
}

void DirectNotes::press(const std::string& t, int note, float v) {
  auto most = [&] { float m = 0; for (auto& [n, x] : fPress[t]) m = std::max(m, x); return m; };
  const float before = most();
  if (v > 0) fPress[t][note] = v; else fPress[t].erase(note);
  if (const float now = most(); now != before) say(t, {E::Press, std::max(0, note), now});
}

// pads may share a note (chords do): it is struck again, and ends with the last pad that holds it
void DirectNotes::strike(Port& p, int key, Held h, float v) {
  if (const auto was = p.held.find(key); was != p.held.end() && (h.pad || was->second.tracks != h.tracks)) lift(p, was);
  if (h.voicing) {
    h.harmony = p.r.pushId.empty() ? al::magnet::pushSource : p.r.pushId;
    say(h.harmony, {E::VoicingOn, h.voicing});
  }
  for (int note : h.notes)
    for (auto& t : h.tracks) {
      if (h.pad && p.pads[{t, note}]++ > 0) say(t, {E::Off, note, 0, 0, 0, p.player});
      say(t, {E::On, note, v, h.pad ? 0 : key >> 8, 0, p.player});
    }
  p.held[key] = std::move(h);
}
void DirectNotes::lift(Port& p, std::map<int, Held>::iterator it) {
  const int channel = it->first >> 8;
  const Held h = std::move(it->second);
  p.held.erase(it);
  if (h.voicing) say(h.harmony, {E::VoicingOff, h.voicing});
  for (int note : h.notes)
    for (auto& t : h.tracks) {
      if (h.pad) {
        const auto n = p.pads.find({t, note});
        if (n != p.pads.end() && --n->second > 0) continue;
        if (n != p.pads.end()) p.pads.erase(n);
      }
      say(t, {E::Off, note, 0, h.pad ? 0 : channel, 0, p.player});
      press(t, note, 0);
    }
}

std::shared_ptr<const MidiSounded> DirectNotes::play(const std::string& port, const uint8_t* b, size_t n, MidiFine fine) {
  if (n < 2 || b[0] < 0x80 || b[0] >= 0xF0) return nullptr;
  const int c = b[0] & 0xF0, ch = b[0] & 15, d1 = b[1], d2 = n > 2 ? b[2] : 0, key = ch << 8 | d1;
  std::unique_lock<std::mutex> g(fM);
  const auto at = fPorts.find(port);
  if (at == fPorts.end() || !fSink) return nullptr;
  Port& p = at->second;
  const DirectRoute& r = p.r;
  auto said = std::make_shared<MidiSounded>();
  fSaid = said.get();
  [&] {
    if (c == 0x80 || (c == 0x90 && !d2)) {
      const auto h = p.held.find(key);
      if (h != p.held.end()) lift(p, h);
      if (!r.pads) p.read(ch, c, d1, d2, 0, fine.on);
      return;
    }
    if (r.learnNotes && c == 0x90 && d2) return;
    if (std::find(r.linked.begin(), r.linked.end(), DirectRoute::control(b[0], d1)) != r.linked.end()) return;
    const float v = fine.on ? (float)fine.v : c == 0xE0 ? (float)((d2 << 7 | d1) - 8192) / 8192.f : (float)(c == 0xD0 ? d1 : d2) / 127.f;
    if (!r.pads && p.read(ch, c, d1, d2, v, fine.on)) return;
    if (c == 0xB0 && d1 == 64 && v <= 0 && r.cc) p.pedal.insert(r.tracks.begin(), r.tracks.end()), p.pedalUp();  // it comes up where it went down
    else if (c == 0xB0 && d1 == 64 && r.cc) p.pedal.insert(r.tracks.begin(), r.tracks.end());
    if (r.song) {
      if (c != 0x90 || !d2 || d1 < 36 || d1 > 99) return;
      r.song->hit(d1 - 36, v, midiNowNs());
      said->push_back({"", {E::On, d1, v}});  // the app's thread only shows it
      return;
    }
    if (r.tracks.empty() && !r.pushHarmony) return;
    if (c == 0x90 && d2) {
      if (!r.pads) strike(p, key, {r.tracks, {d1}}, v);
      else if (const auto& notes = (*r.pads)[(size_t)(d1 & 127)]; !notes.empty())
        strike(p, key, {r.tracks, notes, true, r.pushHarmony ? al::magnet::packVoicing(notes) : 0},
               r.vel ? (*r.vel)[(size_t)(d2 & 127)] : v);
    } else if (c == 0xE0 && r.wheel != DirectRoute::None) {
      for (auto& t : r.tracks) say(t, r.wheel == DirectRoute::Bend ? E{E::Bend, 0, v} : E{E::Cc, 1, (v + 1) / 2});
    } else if (c == 0xB0 && r.cc && (d1 != 64 || v > 0)) {
      for (auto& t : r.tracks) say(t, {E::Cc, d1, v});
    } else if (c == 0xD0 && r.pressure) {
      for (auto& t : r.tracks) press(t, -1, v);
    } else if (c == 0xA0 && r.pressure) {
      if (!r.pads) for (auto& t : r.tracks) press(t, d1, v);
      else if (const auto h = p.held.find(key); h != p.held.end())
        for (auto& t : h->second.tracks) for (int note : h->second.notes) press(t, note, v);
    }
  }();
  fSaid = nullptr;
  if (said->empty()) return nullptr;
  const auto hit = c == 0x90 && d2 && d1 < 128 && !r.lightOut.empty() ? r.hit : nullptr;
  const std::string out = hit ? r.lightOut : "";
  g.unlock();
  if (hit) {  // the sound is on its way: now the light
    std::lock_guard<std::mutex> l(fLampM);
    if (const auto& m = (*hit)[(size_t)d1]; fLamp && m.size) {
      fLamp(out, m.bytes.data(), m.size);
      said->padLit = true;
    }
  }
  return said;
}

void DirectNotes::play(const std::string& port, MidiIn& m) {
  if (!m.b.empty()) {
    m.sounded = play(port, m.b.data(), m.b.size(), m.fine);
    return;
  }
  std::lock_guard<std::mutex> g(fM);
  const auto at = fPorts.find(port);
  if (at == fPorts.end() || !at->second.r.named || m.move.kind == MidiNoteMove::None) return;
  MidiSounded said;
  fSaid = &said;
  at->second.moveNamed(m.move);
  fSaid = nullptr;
  if (!said.empty()) m.sounded = std::make_shared<MidiSounded>(std::move(said));
}

}  // namespace fn::ctl
