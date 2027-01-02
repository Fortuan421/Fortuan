// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// What the Shapeshift pads did to knobs while a take was recorded ("Your playing", Listens to: Shapeshift) becomes automation of
// these knobs: playback and an export then sound like what was heard. The engine notes the moves at the song's own beats
// (engine: core/mod_watch.h ModTape), so the lane stands where the sound was, whatever the buffer or a stall of the window.
#pragma once
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "../engine/core/mod_watch.h"
#include "song/song.h"

namespace fn::song {

using PadMove = al::ModTape::Move;
// The moves, in the order they were heard, written over an old lane. Between from and to only; where two rounds of a loop moved it,
// the later one counts
std::vector<Pt> padLane(std::vector<Pt> old, const std::vector<PadMove>& moves, double from, double to);

class PadMoves {
 public:
  using Which = std::function<bool(int track)>;
  void start(const Song& s, double at, Which which = {});  // from this beat on, for the knobs of these tracks (none: all)
  void look(const Song& s, double now);         // every frame that plays: reads what came, finds knobs that came later; now: the beat heard
  bool on() const { return fOn; }
  void drop() { fOn = forTake = false; fKnobs.clear(); }
  struct Until { double loop = 0, from = -1e9, to = 1e9; bool all = true; };  // the loop's length (0: off), the punch range; not all: what still moves waits
  // into the song; returns how many knobs. along: into the newest undo step. Goes on listening until drop()
  int keep(Song& s, const Until& u, bool along);
  bool forTake = false;                         // a recording's (files/record.cpp), not the Automation button's

 private:
  struct Knob { std::shared_ptr<al::ModWatch> w; uint64_t at = 0; std::vector<PadMove> got; bool carried = false; };  // carried: its first move is from before the start
  void find(const Song& s, bool first);
  std::map<std::string, Knob> fKnobs;  // by the watch's name: the knob + "#" + the modulator
  Which fWhich;
  double fFrom = 0, fNow = 0;
  bool fOn = false;
};

}  // namespace fn::song
