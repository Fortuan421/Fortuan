// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NUI stage 16): files, export and recording.
//  - Exporter: the song (or stems) rendered by 421Thalamus offline (the engine's 'bounce'), then loudness / limiter /
//    dither on a worker thread, written as WAV, FLAC or MP3, with a loudness report beside the file.
//  - the Export window (the Settings › Export rows + where to + progress), Save As, Import audio (places the file at the
//    playhead), Record (takes into the selected audio track, or a new one), the first-start import from the Electron app
//    (its migrate folder, docs/native-migration.md section 4) and the arrangement picture saved in every .421 (preview/).
// FileServices is owned by AppCore and registers its commands in the app frame's one command registry.
#pragma once
#include "files/improve.h"
#include <atomic>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "files/audio.h"
#include "files/live_rec.h"
#include "files/note_rec.h"
#include "files/edit_safe.h"
#include "files/take_safe.h"
#include "files/voice_in.h"
#include "midiwin/sound.h"
#include "include/core/SkRect.h"
#include "include/core/SkFontMgr.h"
#include "include/core/SkImage.h"
#include "include/core/SkRefCnt.h"

class SkCanvas;

namespace fn {
class Host;
namespace ui { class Window; class View; class ArrangeScreen; struct MenuItem; struct SlotSound; }
namespace frame { class AppFrame; class Json; class Prefs; }
namespace song { class Song; class Engine; }
}  // namespace fn

namespace fn::files {

struct ExportSettings {
  Format format = Format::Wav;
  int bits = 24, mp3Kbps = 320;
  double rate = 48000;
  std::string range = "song";  // song | loop | playhead | film (from..to, beats)
  double from = 0, to = 0;
  double tail = 2;
  double lufs = 0;             // 0 = off
  double normPeak = 1;         // 1 = off
  bool limiter = true;
  double ceiling = -1;
  std::string dither = "tpdf"; // tpdf | shaped | strong | off
  bool mix = true;             // false = the stems alone
  bool report = true, stems = false, stemsByGroup = false;
  bool midi = false;           // the song's notes as a .mid beside the file
  std::string fileName = "{song}";
  bool flacBest = true;
  int render = 1;              // high-quality render: the engine plays at this many times `rate`, then `filter` brings it down
  bool cleanDevices = false;   // every device's "clean" switch on (always with render > 1): the mix stays, less aliasing
  std::string filter = "reference";  // an id of al_hqsrc.h
  double renderRate() const;   // the engine's rate for this export (never above 384 kHz)
  std::vector<std::string> only;  // stems of these tracks and no others; empty = every track that plays
  bool preFader = false;       // stems before the track's fader, pan and sends (after its devices)
  bool level = false;          // of these: volume, pan and VCA are put in afterwards. So a track sounds as it goes to its group or the Master
  std::vector<std::string> returns;  // also these returns, each as it sounds, before the Master
  std::string returnsMode = "each";  // stems: the returns in each stem | separate (dry stems, a stem per return) | both
  std::string stemDir;         // where the stems go, "" = "<name> stems/" beside the file
  bool songInStemName = true;  // "Fractals 1 Kick.wav" (false = "1 Kick.wav", for renders the app takes in again)
  static ExportSettings fromPrefs(const frame::Prefs& p);
};
// presets of your own, kept in this computer's settings: under a name, deleted (false = none of yours is picked)
void saveExportPreset(frame::Prefs& p, const std::string& name);
bool deleteExportPreset(frame::Prefs& p);
// a preset's values into the Export rows (custom = nothing changes)
void applyExportPreset(frame::Prefs& p, const std::string& preset);
// what to look at before this export is written, one sentence each (nothing = all good). outDir: for the free space, may be ""
std::vector<std::string> exportCheck(const song::Song& s, const ExportSettings& es, double cursorBeat, const std::string& outDir);
// the next free version of an exported file: "Song.wav" -> "Song v2.wav" -> "Song v3.wav"
std::string nextVersion(const std::string& path);
// "{song}" / "{date}" filled in, characters a file name cannot hold replaced
std::string exportFileName(const std::string& pattern, const std::string& song);

// reads the bounce file while the engine still writes it
struct BounceWave {
  static constexpr int kBins = 300;
  static constexpr size_t kHead = 44;  // the engine's WAV header
  std::vector<float> peaks;
  void start(const std::string& path, double frames);
  bool read();  // true = more of the wave is there
  void done();
  ~BounceWave() { done(); }

 private:
  std::FILE* fFile = nullptr;
  std::string fPath;
  double fFrames = 1;
  size_t fAt = 0;
};

class Exporter {
 public:
  Exporter(song::Song& s, song::Engine& e, std::string workDir);
  ~Exporter();
  // outPath = the main file (its extension is set from the format); stems go into "<name> stems/" beside it
  bool start(const ExportSettings& es, const std::string& outPath, double cursorBeat, std::string& err);
  void poll();  // UI thread: steps the jobs (call on display frames while busy())
  bool busy() const { return fState != Idle; }
  double progress() const;
  std::string status() const;
  void cancel();
  BounceWave& wave() { return fWave; }
  bool ok() const { return fOk; }
  const std::vector<std::string>& written() const { return fWritten; }
  const std::string& summary() const { return fSummary; }
  struct Stem { std::string track, file; };
  std::vector<Stem> stems() const;  // the stems it was asked for: the (first) track in each, and its file
  bool cancelled() const { return fCancel; }
  std::function<void()> onDone;

 private:
  struct Job { std::string name, out; std::vector<std::string> only; bool ret = false; };
  void next();
  void bounced(bool ok, const std::string& res);
  void finish(bool ok, const std::string& msg);
  enum State { Idle, Bouncing, Processing };
  song::Song& fSong;
  song::Engine& fEngine;
  std::string fWork, fMain;
  BounceWave fWave;
  ExportSettings fES;
  std::vector<Job> fJobs;
  size_t fAt = 0, fN = 1;  // the job being made, and how many are made side by side
  std::string bounceFile(size_t k) const { return fWork + (k ? "/bounce-" + std::to_string(k + 1) + ".wav" : "/bounce.wav"); }
  double fFrom = 0, fTo = 0;
  State fState = Idle;
  std::thread fWorker;
  std::atomic<bool> fWorkDone{false};
  bool fWorkOk = false, fOk = false;
  std::atomic<bool> fCancel{false};
  std::string fWorkErr, fSummary;
  std::vector<std::string> fWritten;
};

// why a recording did not start, in plain words, from the engine's answer ("\"ok\":false,\"error\":\"...\"")
std::string recordProblem(const std::string& answer);
std::string inputChannels(const std::string& in);  // "1+2" -> "[0,1]", the engine's channel list

class FileServices {
 public:
  FileServices(Host& host, ui::Window& win, frame::AppFrame& frame, ui::ArrangeScreen* arr);
  ~FileServices();
  void openExport(bool stems, bool only = false);  // only = the stems without the mix
  // "Upsample or add detail to a file": the window for one finished audio file ("" = asks for it)
  void openImprove(const std::string& path = "");
  Improver* improver() { return fImprove.get(); }  // tests
  void quickExport(bool stems);  // straight to the save dialog, with the settings the Export window has now
  // every track as it sounds, from the song's start, as WAV files in a folder of ours (Export as DAWproject). done: the files,
  // which are gone once it returns; none = it did not work, and the person knows why
  void renderTracks(std::function<void(const std::vector<Exporter::Stem>& files)> done) { renderTracks({}, std::move(done)); }
  struct TrackRender {  // as in ExportSettings
    std::vector<std::string> only;      // none and returns = the returns alone
    bool preFader = false, flac = false;  // flac: FLAC files
    std::vector<std::string> returns;
    bool level = false;
    std::string dir;                    // the files go here and stay
  };
  void renderTracks(const TrackRender& how, std::function<void(const std::vector<Exporter::Stem>& files)> done);
  bool renderCancelled() const { return fExp && fExp->cancelled(); }  // the last one, by the user
  std::function<bool(const std::string& track)> mayRecord;  // false: somebody else has that track (app/together), and it said so
  void exportAgain();  // the last export of this song once more, with the choices of now, under the next version number
  void saveAs(std::function<void(bool saved)> done = nullptr);
  std::function<std::string()> exportNote;  // something the finished export should say too, "" = nothing (Vocal: lines still in the sketch voice)
  std::function<void(const std::string& path, const std::string& ext)> saveOther;  // Save As… for another program: "als", "dawproject" (rest/files_c.cpp)
  std::function<void()> onSavedAs;  // the song has a new name and place (its tab says so)
  void importAudio();
  // "Load a file" of the Sampler: the file becomes the song's own audio, done gets its id (not called when nothing was loaded)
  void importSample(std::function<void(const std::string& id)> done, const std::string& path = "");  // path: this file, no dialog
  bool placeAudio(const std::string& path, std::string& err);  // at the play position, on the selected track
  bool placeAudioAt(const std::string& path, int track, double beat, std::string& err);  // task NGP2: a drop on a track row
  std::string placePcm(const Pcm& p, const std::string& name, int track, double beat, std::string& err);  // the clip's id, "" = failed
  bool readForSong(const std::string& path, Pcm& p, std::string& err);
  // asks what to do with the files first (rest/add_audio.cpp); not set = they are placed as they are
  std::function<void(std::vector<std::string> paths, int track, double beat)> addAudio;
  // ---- Record (record.cpp, task RECB). Goes to the armed tracks: audio tracks take the input, instrument tracks the notes
  // played on them (MIDI keyboard, Push, keyboard piano, Chord Match). Nothing armed = the selected track; an audio input
  // with no audio track = a new one. With the loop on, every pass adds its notes (overdub). One undo step.
  void toggleRecord();
  // input of an audio track, saved with the song: t.recIn "1", "2", "1+2" (default), t.mon "auto" | "in" ("" = off)
  std::string inputDefault = "1+2", monitorDefault;  // for tracks without a choice of their own; then syncMonitor()
  bool onAudioTrack(int track) const;
  std::string trackInput(int track) const;
  void setTrackInput(int track, const std::string& in);
  std::string monitoring(int track) const;
  void setMonitoring(int track, const std::string& mode);
  int monitorButton(int track) const;                      // the header's button: -1 none, 0 off, 1 auto, 2 in
  bool monitorHeard(int track) const;                      // In, or Auto while armed and not playing back (as the engine has it)
  void pickMonitor(int track, const std::string& mode);    // from that button and its menu
  void monitorMenu(int track, SkPoint at);
  void armMenu(int track, SkPoint at);
  std::vector<ui::MenuItem> inputItems(int track);         // which input channels a track listens to
  VoiceIn* voice() { return fVoice.get(); }                // Sing Synth, Mouth Kit and Cortex on the microphone
  bool punching() const;                  // Record keeps only what lies between the locators (rec.punch)
  void measureOutboard(const std::string& name, bool synth, std::function<void(bool ok, double ms, const std::string& why)> done);  // the way through the hardware (devices/panel.cpp)
  bool outboardOpen() const { return fOutbOpen; }  // an Outboard takes from the input: it stays open
  void syncMonitor(bool force = false);   // tells the engine which tracks hear the input (sent only when it changed)
  // ---- sound from before Record (early.cpp)
  void syncEarly();                       // tells the engine which armed inputs to keep, and for how long (sent only when it changed)
  void keepPlayed();                      // what the armed tracks just heard becomes clips
  void compareTake(int track);            // the microphone now against the take under the playhead, in words (same_take.cpp)
  std::string takeSaid;                   // what it said last (tests)
  std::function<void(std::function<std::function<void()>()>)> offThread;  // work on a job's thread; what it returns runs here. Unset: at once
  int earlySeconds() const;               // the setting rec.early, 0 = off
  std::string earlyLine() const { return fEarlySent; }  // tests
  // ---- a crash or a power cut leaves nothing behind (take_safe.h)
  TakeSafe safe;
  EditSafe edits;  // every edit on the disk a moment after it was made
  int putBack(const LostTakes& l, std::string& err);         // take_back.cpp
  std::string takesFolder();                                 // where a recording that begins now is written
  std::function<void(song::Song&)> nameSong;                 // gives the song its name in the autosave folder
  const NoteRec& noteTake() const { return fNotes; }
  std::string monitorLine() const { return fMonSent; }  // tests
  // tests: what the input would say, 0..1; below 0 = ask the engine
  float testInput = -1;
  // The input's level under the transport's Record button while nothing records (Ilja, 25 Dec 2026). It only looks at an input
  // that is open already (a track you hear through, an armed track whose last seconds are kept, Capture on Input) and never
  // opens one. A few times a second on the platform's timer, no frame unless the level shows something else.
  void hear();       // something changed: looks if there is an input to look at
  void hearLater();  // AppCore::timeUp
  bool inputWanted() const;
  std::function<bool()> front;  // the app is in front
  bool recording() const { return fRec != RecOff || (fLive && fLive->on()); }
  bool taking() const { return recording() || fSlotSound; }  // or sound goes into a slot of the Clips view: the song has to stay until it is in
  LiveRecorder* live() { return fLive.get(); }  // recording while Live plays (live_rec.h)
  ui::View* tickView() { return fTick.get(); }  // the wake that recording uses
  bool fDiscard = false;  // the recording that ends now is thrown away (rec.discard)
  std::function<void()> onRecording;  // a recording begins or ended (the metronome follows)
  // task NGP8 (rec.computer): how the next recording goes; reset after it ends
  std::string recInput;        // "" = the default input, "computer" = what the computer plays
  std::string recTakeName;     // "" = "Take N"
  bool recTrim = false;        // silence trimmed off both ends of each take
  bool recNewTrack = false;    // the takes go on a new track
  std::function<void(int track)> onRecorded;   // after the takes are placed (the first take's track, -1 none)
  // first start: projects and the recent list from the Electron app's migrate folder; returns how many projects came
  int importFromElectron(const std::string& migrateDir, std::string& msg);
  std::string electronMigrateDir() const;
  // at start: takes the old app's hand-over when it is new (READY differs from the stamp we kept); shows a notice
  void autoImportFromElectron();
  Exporter* exporter() { return fExp.get(); }  // tests

 private:
  friend class LiveRecorder;
  std::unique_ptr<LiveRecorder> fLive;
  void registerCommands();
  void rememberExport(const std::string& out, bool only);
  void runExport(Exporter* ex, ui::View* panel, const ExportSettings& es, const std::string& out, bool only);
  ui::View* fPanel = nullptr;  // the Export window opened last (it may be closed)
  std::string lastExport(bool* only = nullptr) const;  // "" = this song was not exported on this computer yet
  Host& fHost;
  ui::Window& fWin;
  frame::AppFrame& fFrame;
  ui::ArrangeScreen* fArr;
  std::unique_ptr<Exporter> fExp;
  std::unique_ptr<Improver> fImprove;
  int fImproveObs = 0;
  bool fSettingDetail = false;  // a detail preset is filling the sliders
  std::string fTracksDir;  // where renderTracks puts them, "" = none now
  enum Rec { RecOff, RecStarting, RecOn, RecStopping } fRec = RecOff;
  // ---- record.cpp
  class RecTick;  // the frame clock wakes it (record.cpp)
  void installRecord();
  void installSound();                  // sound_keep.cpp: Capture's sound buffer
  void uninstallSound();
  std::string placeSound(const midiwin::SoundBuffer::Part& p, int track, double at);
  void uninstallRecord();
  void startNotes();
  void slotSoundStart(const std::string& track, std::function<void(bool)> started);  // slot_sound.cpp
  void slotSoundStop(std::function<void(ui::SlotSound&&)> done);
  bool fSlotSound = false;                        // the recorder works for a slot of the Clips view
  void recSigns();                      // the level of every track that records, for its header
  bool fLevelAsked = false;
  float fInLevel = 0;
  void heard(float v);                  // 0..1, below 0 = no input is open
  double fHearDue = 0;                  // when the next look is, 0 = nobody looks
  float fHeard = -1;
  void recTick();                       // about 20 times a second while recording: the picture, the loop's passes
  void finishRecordWhenReady();
  void writePass(bool final);
  void keepPads(song::Song& s, bool all);
  void endRecord(int audioTakes, int firstTrack, const std::string& err);
  void placeTakes(const frame::Json& takes, int& n, int& first, std::string& err);
  void drawTake(SkCanvas* c, const SkRect& area);
  std::string armedInputs() const;                             // the armed audio tracks as the engine's list, "" = none
  void hideEarly(const std::string& clip, double seconds);     // the first seconds of its recording go left of the clip's start
  std::string fEarlySent, fEarlyWhy;                           // what the engine was told; why it keeps nothing
  double fEarly = 0; std::string fEarlyClip;                   // this recording: the most seconds from before Record, and that clip
  void resetOptions();
  void recChanged();
  std::vector<std::string> fRecAudio, fRecNotes;  // track ids of this recording ("new" = an audio track made with the take)
  std::unique_ptr<ui::View> fTick;
  std::unique_ptr<VoiceIn> fVoice;
  NoteRec fNotes;
  std::function<void()> fFinishRecord;
  double fFinishRecordBy = 0;
  bool fSound = false;                            // a take holds more than exact silence
  song::Song* fRecSong = nullptr;                 // the song it goes into
  bool fWasPlaying = false, fHeardPlay = false;   // it played before Record; playback has begun since
  int fPass = 0, fTakes = 0;
  int fPadKnobs = 0;                              // knobs the Shapeshift pads moved (song/pad_moves.h)
  bool fLoopOn = false, fPunch = false, fPiece = false;  // fPiece: only the marquee is recorded, fLoopA..fLoopB
  // a recording with a fixed length (prefs rec.fixed, rec.fixedBars): how many beats after its start it ends, 0 = open
  double fFixLen = 0, fFixFrom = 0;
  int fFixPass = 0;             // the loop's pass it began in
  bool fFixDone = false;        // it got there by itself
  double fixedAt(double beat, int pass) const;       // beats since its start, loop passes counted
  double fixedEnd(int* pass) const;                  // the song beat (and pass) it ends at
  double fixedSeconds(double from) const;            // how long a take that began at `from` is
  double fLoopA = 0, fLoopB = 0;
  double fDrawnTo = 0;
  bool fOutbOpen = false;
  std::vector<std::pair<double, float>> fTakeLevels;  // beat and input level of the running pass, for the wave in the red clip
  std::string fMonSent;                           // the monitor list the engine has
};

// the song's key: what Song info says, else the key that fits its notes best (then guessed). root -1 = nothing to say.
// The start screen's picture and the chord windows both ask here, so they never give two answers
struct KeyFit { int root = -1; bool minor = false, guessed = false; };
KeyFit fittingKey(const song::Song& s);

// the pictures a .421 carries at its front: {"preview/icon.png" 512x512, "preview/wide.png" 1280x720}: the song's name,
// tempo, length, track count and its arrangement from edge to edge (Finder, Explorer, the start screen): song_picture.cpp
std::vector<std::pair<std::string, std::string>> songPreviews(const song::Song& s, sk_sp<SkFontMgr> fonts);
// the wide one out of a saved .421, at most `width` pixels wide (reads only the front of the file); null = it carries none
sk_sp<SkImage> songPicture(const std::string& path, int width);

// a JPEG or PNG for the song's cover (null = not one); prepCover also makes it at most 2048 pixels wide or high
sk_sp<SkImage> decodePicture(const std::string& bytes);
bool prepCover(std::string& bytes, std::string& err);

}  // namespace fn::files
