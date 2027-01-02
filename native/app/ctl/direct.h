// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the direct way of what is played to the engine, with nothing of the app's thread in it. That thread says ahead of
// time what a port plays (routes); the MIDI system's own thread plays it (play) and hands the message on together with what it has
// sounded, so the app records and shows it and sounds only the rest (MidiSounded, ctl/midi.h). A key that went down this way comes up
// this way, on the same tracks, whatever changed in between.
#pragma once
#include <array>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "ctl/fingers.h"
#include "ctl/midi.h"
#include "perform/deck.h"
#include "song/live_event.h"

namespace fn::ctl {

struct DirectRoute {
  std::vector<std::string> tracks;  // engine track ids; none: the app's thread plays, this one only follows the controller's setup
  using Pads = std::array<std::vector<int>, 128>;
  std::shared_ptr<const Pads> pads;                   // the notes each pad plays; null: a keyboard, note for note
  std::shared_ptr<const std::array<float, 128>> vel;  // the strength of a pad's hit; null: as played
  bool cc = false, pressure = false, pushHarmony = false;
  bool named = false;  // generic keyboards can play MIDI 2.0 named notes
  bool learnNotes = false;  // note-ons are for MIDI learn
  std::string pushId;
  enum Wheel : uint8_t { None, Bend, Mod } wheel = None;  // what the pitch wheel or a touch strip moves
  Mpe mpe;                      // keyboards
  std::shared_ptr<perform::Deck> song;  // a song is played from the pads (ctl/song_pads.h): a hit is only that
  struct Light { std::array<uint8_t, 16> bytes{}; size_t size = 0; };
  using Lights = std::array<Light, 128>;
  std::shared_ptr<const Lights> hit;  // indexed by the physical pad's MIDI note
  std::string lightOut;               // where to
  std::vector<int> linked;      // controls that move something else (control()): the app's thread has them
  static int control(int status, int num) { return ((status & 0xF0) == 0x80 ? status + 0x10 : status) << 8 | ((status & 0xF0) == 0xE0 ? 0 : num); }
};

class DirectNotes {
 public:
  using Routes = std::map<std::string, DirectRoute>;  // by input port id
  void route(Routes r, song::LiveSink sink);          // app's thread
  using Lamp = std::function<void(const std::string& out, const uint8_t* b, size_t n)>;
  void lamp(Lamp f) { std::lock_guard<std::mutex> g(fLampM); fLamp = std::move(f); }  // null: no lights; back when none is being sent
  // one whole message; fine: its MIDI 2.0 value. What it sounded, null: nothing
  std::shared_ptr<const MidiSounded> play(const std::string& port, const uint8_t* b, size_t n, MidiFine fine = {});

  void play(const std::string& port, struct MidiIn& m);

 private:
  struct Held { std::vector<std::string> tracks; std::vector<int> notes; bool pad = false; int voicing = 0; std::string harmony; };
  struct Port : Fingers<std::string> {
    DirectNotes* all = nullptr;
    uint32_t player = 0;
    DirectRoute r;
    std::map<int, Held> held;  // channel and key -> what it plays
    std::map<std::pair<std::string, int>, int> pads; // per controller
    std::set<std::string> pedal;  // the tracks whose sustain pedal this one holds down
    void pedalUp() { for (auto& t : pedal) all->say(t, {song::LiveEvent::Cc, 64, 0}); pedal.clear(); }
    std::vector<std::string> targets() override { return r.tracks; }
    void sound(const std::string& t, const song::LiveEvent& e) override {
      auto tagged = e; tagged.player = player; all->say(t, tagged);
    }
    void switched() override { letHeldGo(); }
    void letHeldGo() { while (!held.empty()) all->lift(*this, held.begin()); }
  };
  void say(const std::string& t, const song::LiveEvent& e);
  void strike(Port& p, int key, Held h, float v);
  void lift(Port& p, std::map<int, Held>::iterator h);
  void press(const std::string& t, int note, float v);  // note -1: the whole channel

  std::mutex fM;  // held for a lookup and the engine's queue, never while the app does anything else
  song::LiveSink fSink;
  std::mutex fLampM;  // never taken with fM
  Lamp fLamp;
  std::map<std::string, Port> fPorts;
  std::map<std::string, std::map<int, float>> fPress;      // track -> note -> pressure: the hardest counts, as in SongModel::pressure
  MidiSounded* fSaid = nullptr;                            // while a message is played
};

}  // namespace fn::ctl
