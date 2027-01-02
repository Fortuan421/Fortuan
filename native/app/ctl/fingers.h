// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: MPE (MIDI Polyphonic Expression): every finger has a channel of its own, so its pitch bend, its pressure and its
// slide move one note. Channel 1 (or 16, when the controller says so) is the master: what comes there is for all fingers.
// One reading of it for both places that need it: the MIDI thread, which sounds the notes (ctl/direct.h, tracks by their engine
// id), and the app's thread, which records and shows them (Generic in ctl/hub.cpp, tracks by their number).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <utility>
#include <vector>

#include "ctl/midi.h"
#include "song/live_event.h"

namespace fn::ctl {

struct Mpe {  // what decides whether a controller is played by fingers
  enum Use : uint8_t { Off, Auto, Always } use = Off;
  bool known = false;      // by its name
  bool pressure = true;    // Settings
};

template <class Track>
class Fingers {
 public:
  using Kind = song::LiveEvent::Kind;
  virtual ~Fingers() = default;
  Mpe mpe;
  bool channels() const { return mpe.use != Mpe::Off && (mpe.use == Mpe::Always || mpe.known || fSaid || fShown); }  // each finger on its own

  bool names() const { return fNotes && mpe.use != Mpe::Off && !channels(); }

  // MIDI 2.0: one note moves. A note that sounds already plays on as it is, the next ones have a finger each
  void moveNamed(const MidiNoteMove& mv) {
    if (mpe.use == Mpe::Off || channels()) return;
    fNotes = true;
    const int i = holder(mv.ch, mv.note);
    Finger& f = i >= 0 ? fFingers[i] : fNext[mv.ch << 7 | mv.note];  // before its note: where that one begins
    if (mv.kind == MidiNoteMove::Reset) { f.bend = 0; f.press = 0; f.slide = .5f; f.slides = f.presses = false; }
    else if (mv.kind == MidiNoteMove::Bend) f.bend = (float)(mv.v * fNoteRange);
    else if (mv.kind == MidiNoteMove::Pitch) f.bend = (float)mv.v;
    else if (mv.kind == MidiNoteMove::Slide) { f.slide = (float)mv.v; f.slides = true; }
    if (i < 0) return;
    sendBend(i);
    // Avoid applying the low-pressure gain to a note that has never sounded with pressure.
    if (mv.kind == MidiNoteMove::Reset && f.sentPress >= 0) sendPress(i);
    if (mv.kind == MidiNoteMove::Reset || f.slides) sendSlide(i);
  }

  // a channel message; v: its value, -1..1 for a bend, else 0..1. True = it was a finger's, or the controller's own setup
  bool read(int ch, int c, int d1, int d2, float v, bool fine) {
    if (setup(ch, c, d1, d2)) return true;
    if (!channels() && mpe.use != Mpe::Off) shows(ch, c, d1, d2);
    if (channels()) return (ch != fMaster || c == 0xE0) && finger(ch, c, d1, d2, v, fine);
    return names() && readNamed(ch, c, d1, d2, v);
  }
  void letGo() { for (int i = 0; i < 16; ++i) end(i); fNext.clear(); }

 protected:
  virtual std::vector<Track> targets() = 0;  // the tracks a new finger plays
  virtual void sound(const Track& t, const song::LiveEvent& e) = 0;
  virtual void begins(const std::vector<Track>&) {}
  virtual void switched() {}  // it plays another way from now on: what is held plainly ends

  struct Finger {
    int pitch = -1;             // the note it holds
    int ch = -1;                // MIDI 2.0: the channel it plays on
    uint64_t age = 0;           // when its last note ended
    std::vector<Track> tracks;  // where it plays
    float bend = 0, press = 0, sentBend = 0, sentPress = -1, slide = .5f, sentSlide = -1;
    bool presses = false, slides = false;  // this channel sends pressure, its place on the pad
  };
  void say(int i, Kind k, float v) { for (auto& t : fFingers[i].tracks) sound(t, {k, fFingers[i].pitch, v, i}); }
  void begin(int i, int pitch, float vel) {
    end(i);
    Finger& f = fFingers[i];
    f.pitch = pitch;
    f.tracks = targets();
    begins(f.tracks);
    say(i, Kind::FingerOn, vel);
    f.sentBend = 0;
    f.sentPress = f.sentSlide = -1;
    sendBend(i);  // a controller says where the finger is before the note starts
    if (f.slides) sendSlide(i);
    if (f.presses) sendPress(i);
  }
  void hand(float bend) {  // the whole hand
    fMasterBend = bend * fMasterRange;
    for (int i = 0; i < 16; ++i) sendBend(i);
  }
  void sendBend(int i) {
    Finger& f = fFingers[i];
    const float st = std::clamp(f.bend + fMasterBend, -48.f, 48.f);
    if (f.pitch < 0 || std::fabs(st - f.sentBend) < 0.004f) return;
    say(i, Kind::FingerBend, f.sentBend = st);
  }
  void sendSlide(int i) {
    Finger& f = fFingers[i];
    if (f.pitch >= 0 && f.slide != f.sentSlide) say(i, Kind::FingerSlide, f.sentSlide = f.slide);
  }
  void sendPress(int i) {
    Finger& f = fFingers[i];
    if (f.pitch < 0 || !mpe.pressure || f.press == f.sentPress) return;
    f.sentPress = f.press;
    // the engine makes loudness of it (squared, down to silence): a light finger stays audible, 14 dB under a firm one
    say(i, Kind::FingerPress, 0.45f + 0.55f * f.press);
  }
  void end(int i) {
    Finger& f = fFingers[i];
    if (f.pitch < 0) return;
    say(i, Kind::FingerOff, 0);
    f.pitch = -1;
    f.age = ++fAge;
    f.tracks.clear();
  }

  Finger fFingers[16];
  uint64_t fAge = 0;
  float fNoteRange = 48;  // semitones: MIDI 2.0, one note's own bend

 private:
  bool releaseNamed(int ch, int note) {
    const int i = holder(ch, note);
    if (i < 0) return false;
    end(i);
    return true;
  }

  // MIDI 2.0: the notes of one channel, each with a finger of its own
  bool readNamed(int ch, int c, int d1, int d2, float v) {
    if (c == 0xE0) { hand(v); return false; }
    if (c == 0x80 || (c == 0x90 && !d2)) return releaseNamed(ch, d1);
    if (c == 0x90) {
      releaseNamed(ch, d1);
      int k = -1;
      for (int q = 0; q < 16; ++q) if (fFingers[q].pitch < 0 && (k < 0 || fFingers[q].age < fFingers[k].age)) k = q;  // the one that has been up the longest
      if (k < 0) return false;  // more than 16: a plain note
      Finger& f = fFingers[k];
      const uint64_t age = f.age;
      const auto next = fNext.find(ch << 7 | d1);
      f = next == fNext.end() ? Finger{} : std::move(next->second);
      if (next != fNext.end()) fNext.erase(next);
      f.ch = ch;
      f.age = age;
      begin(k, d1, v);
      return true;
    }
    if (c != 0xA0) return false;
    const int i = holder(ch, d1);
    Finger& f = i >= 0 ? fFingers[i] : fNext[ch << 7 | d1];
    f.press = v;
    f.presses = true;
    if (i >= 0) sendPress(i);
    return true;
  }

  int holder(int ch, int note) const {
    for (int i = 0; i < 16; ++i) if (fFingers[i].pitch == note && fFingers[i].ch == ch) return i;
    return -1;
  }

  std::map<int, Finger> fNext;  // channel and key -> expression received before the note
  bool fNotes = false;

  void again() { switched(); letGo(); }
  // the controller's own setup: how far a bend goes, and which channels are its fingers (true = nothing else is to do)
  bool setup(int ch, int c, int num, int v) {
    if (c != 0xB0) return false;
    if (num == 101 || num == 100) { (num == 101 ? fRpnHi : fRpnLo)[ch] = v; return channels(); }
    if (num != 6 || fRpnHi[ch] != 0) return false;
    if (fRpnLo[ch] == 0) (ch == fMaster ? fMasterRange : fRange) = (float)std::clamp(v, 0, 96);  // semitones
    else if (fRpnLo[ch] == 7) fNoteRange = (float)std::clamp(v, 0, 96);
    else if (fRpnLo[ch] == 6 && (ch == 0 || ch == 15)) {
      if (v == 0) {  // it plays as a plain keyboard again
        if (ch == fMaster && fSaid) { fSaid = false; again(); }
        return mpe.use != Mpe::Off;
      }
      fMaster = ch;
      fRange = 48;
      fMasterRange = 2;
      if (!fSaid) { fSaid = true; again(); }
    } else return false;
    return channels();
  }
  // It never said so, but two notes held on channels of their own that bend differently are fingers
  void shows(int ch, int c, int d1, int d2) {
    if (ch == 0) return;
    if (c == 0x90 && d2 > 0) fHeld[ch] = true, fBent[ch] = 8192;
    else if (c == 0x80 || c == 0x90) fHeld[ch] = false;
    else if (c == 0xE0) fBent[ch] = (d2 << 7) | d1;
    if (c != 0xE0) return;
    for (int i = 1; i < 16; ++i)
      if (i != ch && fHeld[i] && fHeld[ch] && std::abs(fBent[i] - fBent[ch]) > 64 && fBent[i] != 8192 && fBent[ch] != 8192) { fShown = true; again(); return; }
  }
  bool finger(int ch, int c, int d1, int d2, float v, bool fine) {
    Finger& f = fFingers[ch];
    if (c == 0xE0) {
      if (ch == fMaster) { hand(v); return false; }  // what is played on the master channel itself bends as on any keyboard
      f.bend = v * fRange;
      sendBend(ch);
      return true;
    }
    if (c == 0x90 && d2 > 0) { begin(ch, d1, v); return true; }
    if (c == 0x80 || c == 0x90) { if (f.pitch == d1) end(ch); return true; }
    if (c == 0xD0 || c == 0xA0) {
      if (c == 0xA0 && d1 != f.pitch) return true;
      f.press = v;
      f.presses = true;
      sendPress(ch);
      return true;
    }
    if (c == 0xB0 && d1 == 74) {  // how high on the pad the finger is: 64 is the middle, exactly
      f.slide = fine ? v : d2 <= 64 ? d2 / 128.f : .5f + (d2 - 64) / 126.f;
      f.slides = true;
      sendSlide(ch);
      return true;
    }
    return c == 0xB0 && d1 == 38;
  }

  int fMaster = 0, fRpnHi[16] = {}, fRpnLo[16] = {}, fBent[16] = {};
  bool fHeld[16] = {};
  float fRange = 48, fMasterRange = 2, fMasterBend = 0;  // semitones
  bool fSaid = false, fShown = false;                    // it said it plays MPE, or it showed it
};

}  // namespace fn::ctl
