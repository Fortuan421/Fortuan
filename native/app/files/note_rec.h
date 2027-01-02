// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task RECB): notes played while recording, and how they land in the song. Fed by the same path as the
// Capture ring (midiwin::Hub::onNote): MIDI keyboards, the Push, the keyboard piano and Chord Match.
//  - a note goes into the MIDI clip under its start; where there is none a clip is made (whole bars, or the loop), and one
//    recording goes on in one clip;
//  - with the loop on, the notes of a pass are written before the next one starts (overdub: every pass is added);
//  - everything one recording writes is one undo step.
// No window, no engine: beats come in, the song changes.
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "files/play_style.h"
#include "pianoroll/note_ops.h"
#include "song/song.h"

namespace fn::song { class Engine; }

namespace fn::files {

struct RecNote {
  std::string track;
  int p = 60;
  double v = 0.8;
  double s = 0, e = 0;  // song beats
  int pass = 0;         // the loop's pass it started in
  bool open = true;     // still held
  std::vector<std::pair<double, float>> bend, press, slide;  // of an MPE finger: song beat, semitones or 0..1
  uint64_t attack = 0, owner = 0;
  int magnetPitch = -1;
};

fm::Value exprOf(const RecNote& r);  // {"nex": {…}} of what a finger did, with only the points that matter; none: it did nothing

class NoteRec {
 public:
  bool lanes = false;          // passes and recordings over older notes become takes (arrange/takes.h), not overdub
  bool quantize = false;       // new notes snap by the Quantize window's settings (Back to played timing undoes it)
  pr::QOpts q;
  double snap = 0.25;
  bool splitStyles = false;    // each play style goes to its own track: runs and repeats, chords and stabs, pads; a slow line stays (files/play_style.h, task PS1)
  style::Learner styles;       // the player's limits: read from the notes as they are written; the caller keeps them between recordings
  bool styleMake = true;       // a style without a track yet gets one; false: its notes stay where they were played

  void begin(double from, bool loop, double a, double b);
  void punch(double a, double b);  // after begin(): only what is played in a..b counts
  void noteOn(const std::string& track, int p, double v, double beat, int pass, uint64_t attack = 0,
              int heard = -1, uint64_t owner = 0);
  void readPitches(const song::Engine& engine);
  bool pendingPitches() const { return !fReadPitches.empty(); }
  void noteOff(const std::string& track, int p, double beat, int pass, uint64_t owner = 0);
  void expr(const std::string& track, int p, char kind, double v, double beat, int pass);  // the held note was bent ('b'), pressed ('p') or slid along its pad ('s')
  bool pending() const;        // finished notes that are not in the song yet
  // writes the finished notes (final: the held ones too, ended at beat/pass); returns the ids of the tracks that changed
  std::vector<std::string> write(song::Song& s, bool final = false, double beat = 0, int pass = 0);
  // the undo step of this recording: call before other changes that belong to it (the audio takes), then finish()
  void joinUndo(song::Song& s);
  bool joined(song::Song& s) const { return fMine && s.store().seq() == fSeq; }  // the newest undo step is this recording's
  void wrote(song::Song& s);   // after such a change
  void finish(song::Song& s, const std::string& label);
  const std::vector<RecNote>& notes() const { return fNotes; }  // not in the song yet (drawn over the timeline)
  double from() const { return fFrom; }
  // clips this recording made are as long as a..b when nothing is in the way (a recording with a fixed length)
  void fitClips(song::Song& s, double a, double b);
  int written() const { return fWritten; }
  int takes() const { return fTakes; }                          // the most takes a track has after this recording (0 = none made)

 private:
  bool writeTakes(song::Song& s, int track, std::vector<RecNote>& list, double end, int pass);
  void splitByStyle(song::Song& s, std::map<std::string, std::vector<RecNote>>& by);  // the notes of each track by play style, onto the style's own track
  std::string styleTrack(song::Song& s, const std::string& from, const char* group);  // the track of a group made from `from` (made now, or found by its "styleOf" mark); "" = none
  std::string clipFor(song::Song& s, int track, double beat);
  std::vector<RecNote> fNotes;
  std::vector<size_t> fReadPitches;
  std::map<std::string, std::string> fClip;  // track id -> the clip this recording made
  std::map<std::string, std::string> fStyleTrack;  // track id + group -> the track of that group, this recording
  double fFrom = 0, fA = 0, fB = 0;
  bool fLoop = false, fPunch = false;
  double fIn = 0, fOut = 0;
  int fWritten = 0, fTakes = 0;
  bool fMine = false;          // the newest undo step is this recording's
  uint64_t fSeq = 0;
  size_t fUndo0 = 0;
};

}  // namespace fn::files
