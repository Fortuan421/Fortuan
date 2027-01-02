// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: MIDI 2.0, Universal MIDI Packets (see ump.h). Numbers from the MIDI Association's M2-104-UM.
#include "ctl/ump.h"

#include <algorithm>

namespace fn::ctl {

void MidiSystem::deliver(const std::string& id, const MidiIn& m, int64_t at) {
  MidiEventTime when(at);
  MidiSoundedBy sounded(m.sounded.get());
  if (m.b.empty()) {
    if (onNoteMove) onNoteMove(id, m.move);
    return;
  }
  MidiFineValue fine(m.fine);
  if (onMmc && isMmcTransport(m.b.data(), m.b.size()) && onMmc(id, m.b.data(), m.b.size())) return;
  const auto& f = isSyncMessage(m.b.data(), m.b.size()) ? onSync : onMessage;
  if (f) f(id, m.b.data(), m.b.size());
}

static double unit(uint32_t v) { return (double)v / 4294967295.0; }
static double both(uint32_t v) {  // -1..1, the middle (0x80000000) exactly 0
  const double d = (double)v - 2147483648.0;
  return d / (d < 0 ? 2147483648.0 : 2147483647.0);
}

std::vector<uint32_t> umpOf(const uint8_t* b, size_t n, int group) {
  if (!n || b[0] < 0x80) return {};
  const uint32_t g = (uint32_t)(group & 15) << 24;
  if (b[0] != 0xF0) {
    const uint32_t kind = b[0] < 0xF0 ? 2 : 1, d1 = n > 1 ? b[1] & 127 : 0, d2 = n > 2 ? b[2] & 127 : 0;
    return {kind << 28 | g | (uint32_t)b[0] << 16 | d1 << 8 | d2};
  }
  const size_t end = b[n - 1] == 0xF7 ? n - 1 : n;
  std::vector<uint32_t> out;
  out.reserve((end + 5) / 6 * 2 + 2);
  for (size_t at = 1; at == 1 || at < end; at += 6) {
    const size_t len = std::min<size_t>(6, end - at);
    const bool first = at == 1, last = at + 6 >= end;
    const uint32_t part = first && last ? 0 : first ? 1 : last ? 3 : 2;
    uint8_t d[6] = {};
    for (size_t i = 0; i < len; ++i) d[i] = b[at + i] & 127;
    out.push_back(3u << 28 | g | part << 20 | (uint32_t)len << 16 | (uint32_t)d[0] << 8 | d[1]);
    out.push_back((uint32_t)d[2] << 24 | (uint32_t)d[3] << 16 | (uint32_t)d[4] << 8 | d[5]);
  }
  return out;
}

size_t UmpReader::length(uint32_t first) {
  static const uint8_t kWords[16] = {1, 1, 1, 2, 2, 4, 1, 1, 2, 2, 2, 3, 3, 4, 4, 4};
  return kWords[first >> 28];
}

void UmpReader::read(const uint32_t* w, size_t n, std::vector<MidiIn>& out) {
  for (size_t i = 0; i < n;) {
    const uint32_t a = w[i];
    const size_t len = length(a);
    if (i + len > n) return;
    const uint8_t st = (uint8_t)(a >> 16), d1 = (a >> 8) & 127, d2 = a & 127;
    switch (a >> 28) {
      case 1:  // clock, time code, start and stop
        if (st == 0xF1 || st == 0xF3) out.push_back({{st, d1}, {}, {}});
        else if (st == 0xF2) out.push_back({{st, d1, d2}, {}, {}});
        else if (st >= 0xF6 && st != 0xFE && st != 0xFF) out.push_back({{st}, {}, {}});  // (active sensing says nothing)
        break;
      case 2:  // a MIDI 1.0 message
        if ((st & 0xF0) == 0xC0 || (st & 0xF0) == 0xD0) out.push_back({{st, d1}, {}, {}});
        else if (st >= 0x80 && st < 0xF0) out.push_back({{st, d1, d2}, {}, {}});
        break;
      case 3: sysex(a, w[i + 1], out); break;
      case 4: voice(a, w[i + 1], out); break;
      default: break;
    }
    i += len;
  }
}

void UmpReader::sysex(uint32_t a, uint32_t b, std::vector<MidiIn>& out) {
  std::vector<uint8_t>& s = fSx[(a >> 24) & 15];
  const int part = (a >> 20) & 15, len = std::min<int>((a >> 16) & 15, 6);  // part: 0 whole, 1 begin, 2 middle, 3 end
  if (part > 3) return;
  if (part < 2) s.assign(1, 0xF0);
  else if (s.empty()) return;  // its beginning is missing
  const uint8_t d[6] = {(uint8_t)(a >> 8), (uint8_t)a, (uint8_t)(b >> 24), (uint8_t)(b >> 16), (uint8_t)(b >> 8), (uint8_t)b};
  for (int i = 0; i < len; ++i) s.push_back(d[i] & 127);
  if (part == 0 || part == 3) {
    s.push_back(0xF7);
    out.push_back({s, {}, {}});
    s.clear();
  } else if (s.size() > 1 << 20) s.clear();
}

void UmpReader::voice(uint32_t a, uint32_t v, std::vector<MidiIn>& out) {
  const int op = (a >> 20) & 15, ch = (a >> 16) & 15, x = (a >> 8) & 127, y = a & 127, v7 = (int)(v >> 25);
  auto say = [&](int status, int d1, int d2, MidiFine f = {}) { out.push_back({{(uint8_t)(status | ch), (uint8_t)d1, (uint8_t)d2}, f, {}}); };
  auto move = [&](MidiNoteMove::Kind k, double to) { out.push_back({{}, {}, {k, ch, x, to}}); };
  switch (op) {
    case 0x8: say(0x80, x, v7); break;
    case 0x9: {  // 16 bits of velocity; 0 is a very quiet note here, not its end. Attribute 3: the note's exact pitch
      const double f = (double)(v >> 16) / 65535;
      if ((a & 255) == 3) move(MidiNoteMove::Pitch, (double)(v & 0xFFFF) / 512 - x);
      say(0x90, x, std::max(1, v7), {true, std::max(f, 1.0 / 65535)});
      break;
    }
    case 0xA: say(0xA0, x, v7, {true, unit(v)}); break;
    case 0xB: say(0xB0, x, v7, {true, unit(v)}); break;
    case 0xC:
      if (a & 1) say(0xB0, 0, (v >> 8) & 127), say(0xB0, 32, v & 127);
      out.push_back({{(uint8_t)(0xC0 | ch), (uint8_t)((v >> 24) & 127)}, {}, {}});
      break;
    case 0xD: out.push_back({{(uint8_t)(0xD0 | ch), (uint8_t)v7}, {true, unit(v)}, {}}); break;
    case 0xE: say(0xE0, (v >> 18) & 127, v7, {true, both(v)}); break;
    case 0x2: case 0x3:  // a registered (2) or the maker's own (3) setting: one message for four
      say(0xB0, op == 2 ? 101 : 99, x);
      say(0xB0, op == 2 ? 100 : 98, y);
      say(0xB0, 6, v7);
      say(0xB0, 38, (v >> 18) & 127);
      break;
    case 0x6: move(MidiNoteMove::Bend, both(v)); break;
    case 0x0:
      if ((a & 255) == 3) move(MidiNoteMove::Pitch, (double)v / 33554432 - x);  // 7 bits of note, 25 of what is between
      else if ((a & 255) == 74) move(MidiNoteMove::Slide, unit(v));
      break;
    case 0x1: if ((a & 255) == 74) move(MidiNoteMove::Slide, unit(v)); break;
    case 0xF: if (a & 1) move(MidiNoteMove::Reset, 0); break;
    default: break;
  }
}

}  // namespace fn::ctl
