// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NUI stage 15): headless checks of analysis and AI.
//   fortuan_native_ai_test --out DIR [--song F.421]
// Stems (STFT, HTDemucs and RoFormer chunking with stand-in models, Quick), archives, SHA-256, sample listening
// (similar, fits), Generate, Sing to notes, MIDI files, the assistant's conversation with a fake AI (Claude
// and OpenAI formats, tool calls, local answers), and screenshots of every screen. Optional, real model (not in CI):
//   FN_ORT_LIB=/path/libonnxruntime.so FN_STEM_MODEL=/path/htdemucs_fp16weights.onnx FN_STEM_WAV=song.wav
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <set>
#include <thread>

#include "scene.h"
#include "samples/sound_model.h"
#include "frame/settings_look.h"
#include "ai/ai.h"
#include "ai/chat_parts.h"
#include "edits.h"
#include "ai/gen_maker.h"
#include "ai/studio.h"
#include "ai/team.h"
#include "ai/unmix.h"
#include "ai/limits.h"
#include "ai/child.h"
#include "arrange/arrange.h"
#include "core/app_core.h"
#include "core/ui/live_sign.h"
#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/encode/SkPngEncoder.h"
#include "miniz/miniz.h"
#include "json.h"
#include "platform/fontmgr.h"
#include "rest/seal.h"
#include "song/song.h"

namespace fs = std::filesystem;
using namespace fn;
using namespace fn::ai;

namespace {
int gFails = 0, gChecks = 0;
void check(bool ok, const std::string& what) {
  ++gChecks;
  if (!ok || std::getenv("FN_VERBOSE")) std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
  if (!ok) ++gFails;
}
std::string f1s(double v) { char b[32]; std::snprintf(b, sizeof b, "%.1f", v); return b; }
double ms(std::chrono::steady_clock::time_point t0) {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

Audio tone(double hz, double secs, double amp = .5, double sr = 44100, double hz2 = 0) {
  Audio a;
  a.sr = sr;
  const size_t n = (size_t)(secs * sr);
  a.ch.assign(2, std::vector<float>(n));
  for (size_t i = 0; i < n; ++i) {
    double v = amp * std::sin(2 * kPi * hz * i / sr);
    if (hz2 > 0) v += amp * .5 * std::sin(2 * kPi * hz2 * i / sr);
    a.ch[0][i] = a.ch[1][i] = (float)v;
  }
  return a;
}
Audio noise(double secs, double amp, uint32_t seed, double sr = 44100) {
  Audio a;
  a.sr = sr;
  std::mt19937 r(seed);
  std::uniform_real_distribution<float> d(-1, 1);
  a.ch.assign(2, std::vector<float>((size_t)(secs * sr)));
  for (size_t i = 0; i < a.frames(); ++i) { a.ch[0][i] = (float)(amp * d(r)); a.ch[1][i] = (float)(amp * d(r)); }
  return a;
}
Audio drums(double bpm, int beats, double sr = 44100) {  // kick on every beat, noise hat on the off beats
  Audio a;
  a.sr = sr;
  const size_t spb = (size_t)(60 / bpm * sr);
  a.ch.assign(2, std::vector<float>(spb * beats, 0.f));
  std::mt19937 r(3);
  std::uniform_real_distribution<float> d(-1, 1);
  for (int b = 0; b < beats; ++b) {
    for (size_t i = 0; i < spb / 3; ++i) {
      const double t = (double)i / sr, v = .8 * std::exp(-t * 18) * std::sin(2 * kPi * (50 + 120 * std::exp(-t * 40)) * t);
      a.ch[0][b * spb + i] += (float)v;
      a.ch[1][b * spb + i] += (float)v;
    }
    for (size_t i = 0; i < spb / 8; ++i) {
      const double v = .3 * std::exp(-(double)i / sr * 60) * d(r);
      a.ch[0][b * spb + spb / 2 + i] += (float)v;
      a.ch[1][b * spb + spb / 2 + i] += (float)v;
    }
  }
  return a;
}
double maxDiff(const Audio& a, const Audio& b, size_t skip = 0) {
  double m = 0;
  for (size_t c = 0; c < a.ch.size(); ++c)
    for (size_t i = skip; i + skip < a.frames(); ++i) m = std::max(m, (double)std::fabs(a.ch[c][i] - b.ch[c][i]));
  return m;
}
Audio sumOf(const std::vector<Audio>& v, size_t n) {
  Audio s;
  s.sr = 44100;
  s.ch.assign(2, std::vector<float>(n, 0.f));
  for (auto& a : v) for (int c = 0; c < 2 && !a.ch.empty(); ++c) for (size_t i = 0; i < n; ++i) s.ch[c][i] += a.ch[c][i];
  return s;
}

struct FakeHttp : Http {
  std::vector<std::string> answers;  // bodies, in order
  std::vector<HttpRequest> seen;
  HttpResponse send(const HttpRequest& r) override {
    seen.push_back(r);
    HttpResponse res;
    if (answers.empty()) { res.status = 500; res.body = "{}"; return res; }
    res.status = 200;
    res.body = answers.front();
    answers.erase(answers.begin());
    return res;
  }
};

struct TestHost : Host {
  std::string dir, pick;
  sk_sp<SkFontMgr> fm = makeSystemFontMgr();
  void requestFrame() override {}
  void setClipboardText(const std::string&) override {}
  std::string clipboardText() override { return {}; }
  void openFileDialog(std::function<void(std::vector<std::string>)> done) override { done(pick.empty() ? std::vector<std::string>{} : std::vector<std::string>{pick}); }
  void toggleFullScreen() override {}
  void minimize() override {}
  void quit() override {}
  std::string settingsDir() override { return dir; }
  sk_sp<SkFontMgr> fontMgr() override { return fm; }
  std::string backendName() override { return "CPU raster"; }
  double displayHz() override { return 60; }
};

struct Rig {
  TestHost host;
  std::unique_ptr<AppCore> app;
  sk_sp<SkSurface> surf;
  std::string out;
  double now = 0;
  int W = 1280, H = 820;
  float zoom = 1;  // pixels per point in the pictures
  Rig(const std::string& dir, const std::string& o, int w = 1280, int h = 820, float z = 1) : out(o), W(w), H(h), zoom(z) {
    fs::create_directories(dir);
    host.dir = dir;
    app = std::make_unique<AppCore>(host, 50, false);
    surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(W, H, SkColorSpace::MakeSRGB()));
  }
  ui::Window& win() { return app->ui(); }
  void frame(double dt = 1 / 60.0) {
    now += dt;
    if (!app->needsFrame(now)) return;
    app->draw(surf->getCanvas(), W, H, zoom, now);
  }
  void settle(double s = 0.5) { for (double t = 0; t < s; t += 1 / 60.0) frame(); }
  void waitJobs(double maxS = 60) {
    for (double t = 0; t < maxS && app->ai()->jobs.busy(); t += 0.02) {
      frame(0.02);
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    settle(0.3);
  }
  void shot(const std::string& name) {
    settle(0.3);
    auto t0 = std::chrono::steady_clock::now();
    app->draw(surf->getCanvas(), W, H, zoom, now, true);
    std::printf("%s: full redraw %.2f ms (CPU raster)\n", name.c_str(), ms(t0));
    SkPixmap pm;
    surf->peekPixels(&pm);
    SkFILEWStream f((out + "/" + name + ".png").c_str());
    SkPngEncoder::Encode(&f, pm, {});
  }
  ui::View* find(ui::View* v, const std::string& t) {
    if (v->hidden()) return nullptr;
    if (v->describe() == t) return v;
    for (auto& k : v->children()) if (ui::View* f = find(k.get(), t)) return f;
    return nullptr;
  }
  void closeAll() { for (ui::View* l : win().layers()) win().closeLayer(l); settle(0.2); }
  void press(SkPoint p) {
    PointerEvent e;
    e.x = p.x() * win().theme().zoom;
    e.y = p.y() * win().theme().zoom;
    e.clicks = 1;
    for (auto kind : {PointerEvent::Move, PointerEvent::Down, PointerEvent::Up}) { e.kind = kind; win().pointer(e); }
  }
  void key(fn::Key k) {
    KeyEvent e;
    e.key = k;
    win().key(e);
  }
};

// a gzip'd tar with one member, made here (so the archive reader is tested without the network)
std::string makeTgz(const std::string& name, const std::string& body) {
  std::string tar(512, '\0');
  std::memcpy(&tar[0], name.data(), name.size());
  char sz[12];
  std::snprintf(sz, sizeof sz, "%011o", (unsigned)body.size());
  std::memcpy(&tar[124], sz, 11);
  tar[156] = '0';
  std::memcpy(&tar[257], "ustar", 5);
  std::memset(&tar[148], ' ', 8);
  unsigned sum = 0;
  for (int i = 0; i < 512; ++i) sum += (unsigned char)tar[i];
  std::snprintf(&tar[148], 8, "%06o", sum);
  tar += body;
  tar.append((512 - body.size() % 512) % 512, '\0');
  tar.append(1024, '\0');
  size_t clen = 0;
  void* c = tdefl_compress_mem_to_heap(tar.data(), tar.size(), &clen, TDEFL_DEFAULT_MAX_PROBES);
  std::string gz = std::string("\x1f\x8b\x08\0\0\0\0\0\0\x03", 10) + std::string((const char*)c, clen) + std::string(8, '\0');
  mz_free(c);
  return gz;
}
// ---- the production skills (ai/skills_*.cpp) on a made-up eight bar loop
std::vector<GNote> hits(std::initializer_list<double> at, int bars, int pitch, double len = .25) {
  std::vector<GNote> n;
  for (int b = 0; b < bars; ++b) for (double x : at) n.push_back({b * 4 + x, len, pitch, .8});
  return n;
}
Value loopSong(const Value& empty) {
  Edit e(empty);
  auto put = [&](const char* inst, const char* name, const std::vector<GNote>& n) {
    const int t = e.addInstrument(inst, name);
    e.addClip(t, 0, 32, name, n);
    return t;
  };
  put("drums", "Kick", hits({0, 1, 2, 3}, 8, 36));
  put("drums", "Snare", hits({1, 3}, 8, 38));
  put("drums", "Hats", hits({.5, 1.5, 2.5, 3.5}, 8, 42));
  put("bass", "Bass", hits({0, .75, 2, 2.5}, 8, 33, .5));
  std::vector<GNote> pad;
  for (int b = 0; b < 8; ++b) for (int p : (b % 2 ? std::vector<int>{53, 57, 60} : std::vector<int>{57, 60, 64})) pad.push_back({b * 4.0, 4, p, .7});
  put("pad", "Pads", pad);
  put("pluck", "Lead", hits({0, 1.5, 3}, 8, 76, .5));
  put("saw", "Vocal", hits({0, 2}, 8, 69, 1.5));
  e.addReturn("hall", "Reverb", {});
  return e.build();
}
bool overlaps(const Value& song) {
  const Edit e(song);
  for (auto& t : e.tracks) {
    std::vector<std::pair<double, double>> c;
    for (auto& x : listOf(t.get("clips"))) c.push_back({numOf(x.get("start")), numOf(x.get("start")) + numOf(x.get("len"))});
    std::sort(c.begin(), c.end());
    for (size_t i = 1; i < c.size(); ++i) if (c[i].first < c[i - 1].second - 1e-6) return true;
  }
  return false;
}
void skillsTest(const std::string& dir, const std::string& out) {
  Rig r(dir, out);
  AiServices* ai = r.app->ai();
  Assistant& a = ai->assistant;
  check(r.app->newSong("empty"), "a new song for the skills");
  r.settle();
  song::Song* s = r.app->arrangement()->song();
  s->restore(loopSong(s->store().root()), "Loop");
  r.app->arrangement()->edited(true);
  r.settle();
  const Value start = s->store().root();
  auto root = [&] { return s->store().root(); };
  auto text = [](const Value& v) { return fm::json::toText(v); };
  const std::string startText = text(start);
  auto ask = [&](const std::string& t) { a.send(t); r.waitJobs(60); return a.messages().empty() ? std::string() : a.messages().back().text; };
  auto reset = [&] { while (text(root()) != startText && r.app->arrangement()->undo()) {} a.clear(); };

  {  // an effect added without a preset: lists and switches as in a new device, never just the first entry of each
    Edit e(start);
    auto p = [&](const char* type, const char* k) {
      const std::string id = e.addFx(0, type, "", {});
      Value v;
      e.editFx(0, id, [&](Value& f) { v = f.get("p").get(k); });
      return v;
    };
    check(text(p("trans", "bl")) == "true" && p("clip", "os").str() == "4x" && text(p("limit", "tp")) == "true" && p("deess", "mode").str() == "split", "an effect added by the assistant works as a new one does");
  }

  {  // a bar number is the ruler's: in 3/4, bar 9 starts on beat 24
    s->setSigMap({{0, 3, 4, 0}}, false);
    const std::string said = ask("Riser and crash into bar 9");
    check(said.find("bar 9") != std::string::npos, "3/4: the answer names bar 9 -> " + said.substr(0, 120));
    double end = -1;  // the riser leads into the bar
    const Value tracks = root().get("tracks");
    for (size_t t = 0; t < tracks.size(); ++t)
      for (size_t c = 0; c < tracks.at(t).get("clips").size(); ++c) {
        const Value clip = tracks.at(t).get("clips").at(c);
        if (clip.get("name").str() == "riser") end = clip.get("start").num() + clip.get("len").num();
      }
    check(std::fabs(end - 24) < 1e-6, "3/4: the riser ends on beat 24, where the ruler shows bar 9 (ends at " + std::to_string(end) + ")");
    reset();
    s->setSigMap({{0, 4, 4, 0}}, false);
    reset();
  }

  {  // one swing for the song: written drums and the arpeggiator effect follow it
    s->setSwing(62);
    const std::string said = ask("Write house drums, 4 bars, at bar 17");
    check(said.find("62 % swing") != std::string::npos, "written drums take the song's swing -> " + said.substr(0, 140));
    Edit e(root());
    e.addFx(0, "arp", "", {});
    const std::string scene = text(fm::scene::Builder(e.build()).build());
    check(scene.find("\"swing\":48") != std::string::npos, "the arpeggiator effect takes it too (62 as drum machines count is 48 of its own)");
    s->setSwing(50);
    check(root().get("swing").isNull(), "straight leaves nothing in the song");
    reset();
  }

  {  // "more of this": what sets the marked part apart is offered to carry on by itself
    Edit e(start);
    const int t = e.addInstrument("pad", "Riser");
    e.addClip(t, 16, 8, "Riser", hits({0}, 2, 57, 2));
    s->restore(e.build(), "Riser");
    const std::string id = s->tracks[(size_t)t].id, pid = "t:" + id + ":vol";
    fm::Value lane;
    std::string err;
    fm::json::read(("{\"" + pid + "\":[{\"b\":16,\"v\":0.2},{\"b\":24,\"v\":0.8},{\"b\":24.001,\"v\":0.2}]}").c_str(), lane, err);
    Edit w(s->value());
    w.setTop("pauto", lane);
    s->restore(w.build(), "Riser volume");
    r.app->arrangement()->edited(true);
    const auto marked = ai->bridge.markedRange;
    ai->bridge.markedRange = [t, pid](song::RangeSel& sel) { sel = {16, 24, {t}, {pid}}; return true; };
    const std::string before = text(root());
    const std::string said = ask("more of this");
    check(said.find("Riser comes in") != std::string::npos && said.find("1 knob moves") != std::string::npos && said.find("Carry Riser") != std::string::npos, "more of this says what stands out: " + said);
    auto last = [&] {
      double end = 0;
      for (const song::Clip& c : s->tracks[(size_t)t].clips) end = std::max(end, c.start + c.len);
      return end;
    };
    check(std::fabs(last() - 32) < 1e-6, "A repeats the marked part once");
    ask("hear B");
    check(last() > 32 + 1e-6, "B carries the track that stands out on, without adding time");
    ai->bridge.markedRange = marked;
    while (text(root()) != before && r.app->arrangement()->undo()) {}
    reset();
  }

  {  // clicked as a person does it: the range menu's entries open their versions, the own song stays until one is chosen
    ui::Window& W = r.win();
    for (const auto& [entry, title] : {std::pair<const char*, const char*>{"Keep Going Into Drop", "Keep going"}, {"Other Ways", "Other ways"}}) {
      a.clear();
      std::string row;
      for (const auto& t : s->tracks) if (t.name == "Bass") row = t.id + "|";
      const std::string was = text(root());  // the bass, its first four bars
      r.app->arrangement()->setRange({0, 16, row, row});
      r.settle();
      r.app->arrangement()->rangeMenu({400, 200});
      r.settle();
      ui::View* item = nullptr;
      for (ui::View* l : W.layers()) if (!item) item = r.find(l, entry);
      check(item != nullptr, std::string("the range menu has ") + entry);
      if (!item) continue;
      const SkRect at = item->winRect();
      r.press({at.centerX(), at.centerY()});
      r.waitJobs(60);
      const std::string said = a.messages().empty() ? std::string() : a.messages().back().text;
      check(said.find(title) != std::string::npos && said.find("Your own is on") != std::string::npos && text(root()) == was, std::string(entry) + " offers versions: " + said.substr(0, 200));
      r.shot(std::string("versions-") + (entry[0] == 'K' ? "keep-going" : "other-ways"));
      ui::View* b = nullptr;
      std::function<void(ui::View*)> walk = [&](ui::View* v) {
        if (v->hidden()) return;
        if (!b && v->describe().rfind("A  ", 0) == 0) b = v;  // "A  Echo"
        for (auto& k : v->children()) walk(k.get());
      };
      walk(W.root());
      for (ui::View* l : W.layers()) walk(l);
      check(b != nullptr, std::string(entry) + " has a button for A");
      if (b) {
        const SkRect br = b->winRect();
        r.press({br.centerX(), br.centerY()});
        r.waitJobs(60);
        check(text(root()) != was, std::string(entry) + ": pressing A puts that version on");
        r.app->arrangement()->undo();
        check(text(root()) == was, std::string(entry) + ": one undo brings the own song back");
      }
      r.app->arrangement()->setRange({});
      r.closeAll();
      reset();
    }
  }

  {  // one song key everywhere: what was chosen wins over what the notes suggest
    const std::string guessed = ask("What key is this?");
    fm::Value k;
    std::string err;
    fm::json::read(R"({"root":4,"scale":"dorian"})", k, err);
    s->setSongKey("prKey", k);
    const std::string chosen = ask("What key is this?");
    check(chosen.find("E dorian") != std::string::npos && chosen != guessed, "the assistant names the chosen key (" + chosen + ")");
    reset();
  }

  // tools: one owner each, a good schema
  std::set<std::string> names;
  bool unique = true, shaped = true;
  for (auto& k : ai->skills.list()) for (auto& t : k.tools) {
    unique = unique && names.insert(t.name).second;
    shaped = shaped && t.schema.get("type") == "object" && t.run && !t.description.empty() && t.name.size() <= 64;
  }
  check(unique && shaped && names.count("sidechain") && names.count("write_drums"), "every tool has one name and a schema (" + std::to_string(names.size()) + ")");

  // every sentence of the lists: answered here, one undo step, no clip over another, and undo brings the song back
  int lines = 0;
  for (auto& k : ai->skills.list())
    for (auto& m : k.menu) {
      if (m.section == "Check") continue;  // measures; tested above
      ++lines;
      if (k.id == "hear" || k.id == "listen" || k.id == "checks" || k.id == "fixit") {  // these listen first (what they hear and do: listen_test); here a test tone
        const std::string was = text(root());
        const size_t before = s->store().undoSteps().size();
        r.app->arrangement()->selectTrack(0);
        const std::string said = ask(m.phrase);
        const size_t steps = s->store().undoSteps().size() - before;
        std::string why;
        if (said.find("Add an API key") != std::string::npos || said.find("no network") != std::string::npos) why += " not answered";
        if (a.waiting() || said.find("…") == said.size() - 3) why += " never finished";
        if (steps > 1) why += " " + std::to_string(steps) + " undo steps";
        if (steps) a.undoLast();
        if (text(root()) != was) why += " undo leaves something";
        check(why.empty(), "\"" + m.phrase + "\"" + why + " -> " + said.substr(0, 160));
        r.closeAll();
        reset();
        continue;
      }
      // transitions need a longer song than the loop, a B version needs a clip
      if (m.section == "Transitions") {
        Edit e(start);
        for (size_t t = 0; t < e.tracks.size(); ++t) if (e.kind((int)t) != "return")
          e.editClips((int)t, [](std::vector<Value>& c) {
            if (c.empty()) return;
            for (double at : {32.0, 64.0}) c.push_back(fm::objWith(fm::objWith(c[0], fm::key("start"), vNum(at)), fm::key("id"), vStr(textOf(c[0].get("id")) + std::to_string((int)at))));
          });
        s->restore(e.build(), "Longer");
      }
      r.app->arrangement()->selectTrack(0);
      if (m.section == "Marked part") {  // the first four bars of the first track are marked
        std::string row;
        for (size_t t = 0; t < s->tracks.size() && row.empty(); ++t)
          if (!s->tracks[t].clips.empty()) row = s->tracks[t].id + "|";
        r.app->arrangement()->setRange({0, 16, row, row});
      }
      const std::string was = text(root());
      if (m.section == "Variations") for (auto& t : s->tracks) if (t.name == "Lead") r.app->arrangement()->select({t.clips[0].id}, false);
      const size_t before = s->store().undoSteps().size();
      a.send(m.phrase);
      const std::string said = a.messages().back().text;
      const size_t steps = s->store().undoSteps().size() - before;
      const bool local = said.find("Add an API key") == std::string::npos && said.find("no network") == std::string::npos;
      const bool list = m.phrase.rfind("Ways", 0) == 0 || m.phrase.rfind("List", 0) == 0 || m.phrase.rfind("What", 0) == 0 || m.phrase == "Stage check";  // it only reads
      // "keep going" offers its ways and leaves the song as it is until one is heard
      const bool offers = said.find("Your own is on") != std::string::npos;
      std::string why;
      if (!local) why += " not answered";
      if (steps != (list || offers ? 0u : 1u)) why += " " + std::to_string(steps) + " undo steps";
      if (offers) {
        if (text(root()) != was) why += " changed before a choice";
        ask("hear A");
        if (text(root()) == was) why += " A changes nothing";
        ask("off");
        if (text(root()) != was) why += " off does not bring it back";
      }
      if (overlaps(root())) why += " clips overlap";
      if (!offers && a.canUndo() != (steps == 1)) why += " undo button wrong";
      if (steps) { a.undoLast(); if (text(root()) != was) why += " undo leaves something"; }
      check(why.empty(), "\"" + m.phrase + "\"" + why + " -> " + said.substr(0, 160));
      if (std::getenv("FN_VERBOSE")) std::printf("  [%s / %s] %s\n    %s\n", m.tab.c_str(), m.section.c_str(), m.phrase.c_str(), said.c_str());
      r.app->arrangement()->setRange({});
      reset();
    }
  check(lines > 70, "the lists hold " + std::to_string(lines) + " sentences");

  // questions never change the song
  for (const char* q : {"What is sidechaining?", "Should I sidechain the bass to the kick?", "How do I glue the drums?", "Why is my mix muddy?", "What is a B version?",
                        "How do I write house drums?", "When should I arrange my loop?", "What are transitions?"}) {
    ask(q);
    check(text(root()) == startText, std::string("a question changes nothing: ") + q);
    a.clear();
  }

  // versions: switching keeps what was changed by hand in between; keep and off
  // versions play equally loud while compared: stand-in renders, off at 0.1, A 0.2, B 0.4, C 0.1
  const auto realListen = ai->bridge.listen;
  auto renders = std::make_shared<int>(0);
  ai->bridge.listen = [renders, dir = std::filesystem::temp_directory_path().string()](const fm::Value&, const std::vector<std::string>&, double, double, double, std::function<void(const std::string&)> done) {
    static const float level[4] = {0.1f, 0.2f, 0.4f, 0.1f};
    const float g = level[(*renders)++ % 4];
    Audio t;
    t.sr = 48000;
    t.ch.assign(2, std::vector<float>(96000));
    for (auto& c : t.ch) for (size_t i = 0; i < c.size(); ++i) c[i] = g * std::sin(float(i) * 0.13f);
    std::string err;
    const std::string wav = dir + "/version.wav";
    done(writeWav(wav, t, err) ? wav : "");
  };
  ask("Sidechain the bass to the kick, 3 ways");
  auto heard = [&] { return r.app->arrangement()->engine().trimNow; };
  check(*renders == 4 && std::fabs(heard() - 0.5f) < 0.01f, "A is twice as loud as the song without it, so it plays at half: " + std::to_string(heard()));
  VariantSet* vs = ai->studio->set();
  check(vs && vs->v.size() == 3 && vs->cur == 0, "three versions, A is on");
  const std::string withA = text(root());
  const size_t count = Edit(start).tracks.size();
  r.app->frame().cmds.run("help.assistant");
  r.shot("assistant-versions");
  auto* tab = static_cast<ui::Button*>(r.find(ai->assistantView, "Commands"));
  const size_t layers = r.win().layers().size();
  if (tab) tab->onClick();
  check(tab && r.win().layers().size() == layers + 1, "the commands open from their one button");
  check(!r.find(ai->assistantView, "Dynamics") && !r.find(ai->assistantView, "Sound"), "no second row of tabs under the chat: the team is the one way to choose");
  r.shot("assistant-list");
  if (r.win().layers().size() > layers) r.win().closeLayer(r.win().layers().back());
  s->setTrackNum(1, "vol", .5);
  ask("Switch to B");
  vs = ai->studio->set();
  check(std::fabs(heard() - 0.25f) < 0.01f, "B plays at a quarter");
  check(vs && vs->cur == 1 && text(root()) != withA && std::fabs(s->tracks[1].vol - .5) < 1e-6, "B is on and the fader moved by hand stays");
  ask("Compare off");
  check(ai->studio->set() && ai->studio->set()->cur == -1 && s->tracks.size() == count, "off: the song without them");
  check(std::fabs(heard() - 1.f) < 0.01f, "off is the quietest: as it is");
  ask("Switch to B");
  r.app->arrangement()->edited(false);
  check(std::fabs(heard() - 0.25f) < 0.01f, "nothing changed: still matched");
  s->setTrackNum(3, "vol", .6);
  r.app->arrangement()->edited(false);
  check(std::fabs(heard() - 1.f) < 0.01f, "another change ends the level match");
  ask("Switch to C");
  ask("Keep C");
  check(!ai->studio->set() && text(root()) != startText, "kept: the set is gone, the change stays");
  check(heard() == 1.f, "kept: the listening level is the song's own");
  ai->bridge.listen = realListen;
  s->setTrackNum(2, "vol", .4);
  check(!a.undoLast() && std::fabs(s->tracks[2].vol - .4) < 1e-6, "the undo button leaves a later change by hand alone");
  r.closeAll();
  reset();

  // drums, chords, melody, bass lock
  auto clipNotes = [&](const std::string& track) { size_t n = 0; for (auto& t : s->tracks) if (t.name == track) for (auto& c : t.clips) n += c.notes.size(); return n; };
  size_t all0 = 0, all1 = 0;
  for (auto& t : s->tracks) all0 += clipNotes(t.name);
  ask("Write techno drums");
  for (auto& t : s->tracks) all1 += clipNotes(t.name);
  check(all1 > all0 + 60, "techno drums: " + std::to_string(all1 - all0) + " notes");
  ask("Chords in A minor for 8 bars");
  ask("Melody over chords");
  check(!overlaps(root()), "drums, chords and a melody one after the other: nothing is written over");
  const std::string one = text(root());
  ask("Another one");
  check(text(root()) != one, "another one: a new melody (" + a.messages().back().text.substr(0, 90) + ")");
  reset();
  // what do you hear: measured always; with the sound model (a stand-in here) also what it sounds like, and the song stays
  {
    const std::string was = text(root());
    std::string said = ask("What do you hear?");
    check(said.find("LUFS") != std::string::npos && said.find("Search by sound") != std::string::npos && text(root()) == was, "hearing without the model: numbers only -> " + said.substr(0, 120));
    struct StandIn : fn::smp::SoundModel {
      StandIn() : SoundModel("", "linux-x64", nullptr) {}
      bool installed() const override { return true; }
      bool ready(const fn::ai::Progress&, const std::atomic<bool>&, std::string&) override { return true; }
      bool hearMono(const std::vector<float>&, const std::function<bool()>&, std::vector<float>& v, std::string&) override { v.assign(fn::smp::kSoundDim, 0.f); v[0] = 1; return true; }
      bool readQuery(const std::string& w, std::vector<float>& v, std::string&) override {
        v.assign(fn::smp::kSoundDim, 0.f);
        v[0] = w == "drum beat" || w == "techno" || w == "dark" ? .9f : .1f;
        return true;
      }
    };
    fn::smp::testSoundModel = []() -> std::shared_ptr<fn::smp::SoundModel> { return std::make_shared<StandIn>(); };
    said = ask("What do you hear?");
    fn::smp::testSoundModel = nullptr;
    check(said.find("drum beat") != std::string::npos && said.find("techno") != std::string::npos && said.find("dark") != std::string::npos && text(root()) == was, "hearing with the model -> " + said.substr(0, 200));
    std::string name;
    for (auto& t : s->tracks) if (name.empty() && !t.clips.empty()) name = t.name;
    said = ask("What does the " + name + " sound like?");
    check(!name.empty() && said.find("I listened to " + name + ",") == 0, "hearing one named track -> " + said.substr(0, 120));
  }
  ask("Lock bass to kick");
  check(ai->studio->set() && text(root()) != startText, "bass lock gives versions");
  reset();
  const double end0 = s->endBeat;
  ask("Arrange my loop");
  r.settle(1);
  check(s->endBeat > end0 * 4 && s->sections.size() > 3, "arranged: " + std::to_string((int)s->endBeat / 4) + " bars, " + std::to_string(s->sections.size()) + " sections");
  r.shot("assistant-arranged");
  // it saves and opens again as it was
  std::string err;
  const std::string file = out + "/arranged.421";
  const std::string saved = text(root());
  check(s->save(file, err) && r.app->openSong(file), "the arranged song saves and opens " + err);
  r.settle();
  check(r.app->arrangement()->song()->endBeat > end0 * 4, "and is as long as before");
}

// ---- the conversation with an AI: history only grows, steps join, a cut answer never runs half a tool
void talkTest() {
  Jobs jobs(1);
  FakeHttp http;
  MemoryKeyStore keys;
  Skills sk;
  int steps = 0, ran = 0;
  bool teach = false;
  Skill k;
  k.id = "t";
  k.local = [](const std::string& t) { return t == "local" ? std::string("done here") : std::string(); };
  k.sys = [&] { return teach ? std::string("Teach.") : std::string("Work."); };
  k.tools = {{"do_it", "x", Json::object(), [&](const Json&) { steps += 2; ++ran; return std::string("did"); }}};
  sk.add(k);
  Assistant a(&http, &keys, jobs, sk);
  a.undoSteps = [&] { return (size_t)steps; };
  a.joinSteps = [&](size_t since) { steps = (int)since + 1; };
  a.undo = [&] { --steps; return true; };
  check(a.setKey("sk-ant-0123456789012345678901234567890"), "a key for the test");
  auto body = [](const char* stop, const char* blocks) { return std::string("{\"stop_reason\":\"") + stop + "\",\"content\":" + blocks + ",\"usage\":{\"input_tokens\":10,\"output_tokens\":5}}"; };
  const std::string think = "{\"type\":\"thinking\",\"thinking\":\"\",\"signature\":\"sig/+=\"}";
  auto turn = [&](const std::string& t) { a.send(t); for (int i = 0; i < 400 && a.busy(); ++i) { jobs.pump(); std::this_thread::sleep_for(std::chrono::milliseconds(1)); } };
  http.answers = {body("tool_use", ("[" + think + ",{\"type\":\"tool_use\",\"id\":\"1\",\"name\":\"do_it\",\"input\":{}}]").c_str()),
                  body("tool_use", "[{\"type\":\"tool_use\",\"id\":\"2\",\"name\":\"do_it\",\"input\":{}}]"), body("end_turn", "[{\"type\":\"text\",\"text\":\"ok\"}]"),
                  body("end_turn", "[{\"type\":\"text\",\"text\":\"ok 2\"}]"), body("max_tokens", "[{\"type\":\"tool_use\",\"id\":\"3\",\"name\":\"do_it\",\"input\":{}}]"),
                  body("refusal", "[]"), body("end_turn", "[{\"type\":\"text\",\"text\":\"ok 3\"}]")};
  turn("go");
  check(ran == 2 && steps == 1 && a.canUndo(), "two rounds of tools are one undo step (" + std::to_string(steps) + ")");
  a.undoLast();
  check(steps == 0 && !a.canUndo(), "undone once");
  turn("local");
  teach = true;
  turn("next");
  const Json b1 = Json::parse(http.seen[2].body), b2 = Json::parse(http.seen[3].body);
  const Json *m1 = b1.find("messages"), *m2 = b2.find("messages");
  bool same = b1.get("system") == b2.get("system") && m2->a.size() > m1->a.size();
  for (size_t i = 0; same && i < m1->a.size(); ++i) same = m1->a[i].dump() == m2->a[i].dump();
  check(same && http.seen[3].body.find("sig/+=") != std::string::npos, "earlier turns, the thinking and the system text are sent again unchanged");
  const std::string last = m2->a.back().dump();
  check(last.find("done here") != std::string::npos && last.find("Teach.") != std::string::npos && last.find("took your last change back") != std::string::npos,
        "what happened in between goes with the new message");
  check(b1.getNum("max_tokens") >= 16000 && b1.get("model") == "claude-opus-5-6", "Opus 5.6 with room to think");
  turn("long");
  check(ran == 2 && a.messages().back().role == "error", "a cut-off answer runs nothing");
  turn("no");
  check(a.messages().back().text.find("declined") != std::string::npos, "a declined question says so");
  turn("again");
  const Json b3 = Json::parse(http.seen.back().body);
  bool alt = true;
  const auto& ms = b3.find("messages")->a;
  for (auto& m : ms) alt = alt && !m.find("content")->a.empty();
  check(alt && a.messages().back().text == "ok 3" && http.seen.back().body.find("\"no\"") == std::string::npos, "and the talk goes on without it");
}

}  // namespace

// ---------------------------------------------------------------- the song's chords and style, read from its tracks
static void songReadTests() {
  struct N { double s, l; int p; };
  auto trk = [](const char* name, const char* preset, const std::vector<N>& ns, double len) {
    std::vector<pr::Note> v;
    for (auto& n : ns) { pr::Note x; x.s = n.s; x.l = n.l; x.p = n.p; x.v = .8f; v.push_back(x); }
    fm::Value clip = fm::emptyObj(), inst = fm::emptyObj(), t = fm::emptyObj();
    auto put = [](fm::Value& o, const char* k, fm::Value x) { o = fm::objWith(o, fm::key(k), x); };
    put(clip, "id", fm::Value::str(fm::edits::newId()));
    put(clip, "start", fm::Value::num(0));
    put(clip, "len", fm::Value::num(len));
    put(clip, "notes", song::Song::notesValue(v));
    put(inst, "preset", fm::Value::str(preset));
    put(t, "id", fm::Value::str(fm::edits::newId()));
    put(t, "name", fm::Value::str(name));
    put(t, "inst", inst);
    put(t, "clips", fm::makeArr({clip}));
    return t;
  };
  auto open = [](song::Song& s, double bpm, std::vector<fm::Value> tracks) {
    fm::Value o = fm::objWith(fm::emptyObj(), fm::key("bpm"), fm::Value::num(bpm));
    o = fm::objWith(o, fm::key("tracks"), fm::makeArr(std::move(tracks)));
    return s.openValue(o, "read");
  };
  // Am F C G, one a bar, then a bar of bare fifths, then a silent bar, then Am
  std::vector<N> pad, bass, drums;
  const std::vector<std::vector<int>> ch = {{57, 60, 64}, {53, 57, 60}, {60, 64, 67}, {55, 59, 62}};
  const int root[4] = {33, 29, 36, 31};
  for (int b = 0; b < 4; ++b) {
    for (int p : ch[(size_t)b]) pad.push_back({b * 4.0, 4, p});
    for (int q = 0; q < 16; ++q) if (q % 4) bass.push_back({b * 4 + q * .25, .25, root[b]});
  }
  pad.push_back({16, 4, 57});
  pad.push_back({16, 4, 64});
  for (int p : ch[0]) pad.push_back({24, 4, p});
  for (int i = 0; i < 28; ++i) drums.push_back({(double)i, .25, 36});
  for (int i = 0; i < 28; ++i) drums.push_back({i + .5, .25, 42});
  song::Song s;
  check(open(s, 145, {trk("Pad", "keys", pad, 28), trk("Bass", "sub", bass, 28), trk("Drums", "drums", drums, 28)}), "a song to read opens");
  const auto c = gen::songChords(s);
  std::string said;
  for (auto& k : c) said += pr::chordName(k.r, k.q) + (k.u ? "?" : "") + "@" + std::to_string((int)k.b) + " ";
  std::printf("   chords: %s\n", said.c_str());
  check(c.size() == 6 && said == "Am@0 F@4 C@8 G@12 " + pr::chordName(c[4].r, c[4].q) + "?@16 Am@24 ", "the song's chords: four heard clearly, bare fifths marked, the silent bar empty: " + said);
  check(s.setChords(c, "x") && s.chords().size() == c.size() && s.chords()[4].u && !s.chords()[0].u, "the ? is kept with the song's chord lane");
  auto style = gen::styleFor(s);
  check(style.genre == "Psytrance" && style.why == "145 BPM, psy bass", "145 with a psy bass: " + style.genre + " / " + style.why);
  song::Song h;
  open(h, 124, {trk("Drums", "drums", drums, 28), trk("Bass", "sub", {{.5, .4, 33}, {1.5, .4, 33}, {2.5, .4, 33}, {3.5, .4, 33}, {4.5, .4, 33}, {5.5, .4, 33}, {6.5, .4, 33}, {7.5, .4, 33}}, 8)});
  style = gen::styleFor(h);
  check(style.genre == "House" && style.why == "124 BPM, kick on every beat", "124 with a kick on every beat: " + style.genre + " / " + style.why);
  check(gen::songChords(*std::make_unique<song::Song>()).empty(), "an empty song has no chords");
  open(h, 174, {trk("Drums", "drums", {{0, .25, 36}, {2.5, .25, 36}, {4, .25, 36}, {6.5, .25, 36}}, 8)});
  style = gen::styleFor(h);
  check(style.genre == "Drum & bass" && style.why == "174 BPM, broken beat", "174 broken: " + style.genre + " / " + style.why);
  open(h, 90, {trk("Log drum", "sub", {{0, 1, 33}}, 4)});
  style = gen::styleFor(h);
  check(style.genre == "Amapiano", "a name in the song says its style: " + style.genre + " / " + style.why);
  if (const char* p = std::getenv("FN_READ_SONG")) {  // by hand: what a real song gets
    std::string err;
    song::Song r;
    if (r.open(p, err)) {
      const auto st = gen::styleFor(r);
      std::printf("   %s: %s (%s)\n   chords:", p, st.genre.c_str(), st.why.c_str());
      for (auto& k : gen::songChords(r)) std::printf(" %s%s@%g+%g", pr::chordName(k.r, k.q).c_str(), k.u ? "?" : "", k.b / 4 + 1, k.l / 4);
      std::printf("\n");
      for (auto& t : r.tracks) { size_t n = 0; for (auto& x : t.clips) n += x.notes.size(); std::printf("     track %s: %zu notes\n", t.name.c_str(), n); }
    } else std::printf("   cannot open: %s\n", err.c_str());
  }
}

// ---------------------------------------------------------------- the Generate window (gen_maker, generate_window)
static void generateTests(const fs::path& root, const std::string& out) {
  using namespace gen;
  Target t;
  t.start = 8;
  t.off = 0;
  t.len = 16;
  t.key = {9, 2};
  const auto minorPc = MusicKey{9, true}.pcs();
  auto inKey = [&](const std::vector<GNote>& n) { return std::all_of(n.begin(), n.end(), [&](auto& x) { return std::find(minorPc.begin(), minorPc.end(), x.p % 12) != minorPc.end(); }); };
  // every genre with every instrument: notes inside the clip, no two of one pitch on top of each other
  int empty = 0, outside = 0, over = 0, all = 0;
  for (auto& g : genres())
    for (auto& r : roles()) {
      State s;
      s.genre = g.name;
      s.role = r.id;
      preset(s, t.key);
      const auto n = make(s, t);
      ++all;
      empty += n.empty();
      std::map<int, double> end;
      for (auto& x : n) {
        if (x.s < -1e-6 || x.s >= t.len || x.s + x.l > t.len + .02 || !(x.l > 0) || x.p < 0 || x.p > 127) ++outside;
        if (end.count(x.p) && end[x.p] > x.s + 1e-3) ++over;
        end[x.p] = std::max(end[x.p], x.s + x.l);
      }
    }
  check(all == 380 && !empty && !outside && !over, "every genre with every instrument makes clean notes (" + std::to_string(empty) + " empty, " + std::to_string(outside) + " outside, " + std::to_string(over) + " overlapping)");
  State s = fresh(t.key);
  s.role = "kick";
  preset(s, t.key);
  s.eu.hum = 0;
  auto k = make(s, t);
  check(k.size() == 16 && k[1].s == 1 && k[1].p == 36, "House kick: four on the floor");
  s.eu.steps = 7; s.eu.hits = 3; s.eu.tie = true;
  k = make(s, t);
  check(k.size() > 2 && std::fabs(k[0].s + k[0].l - k[1].s) < 1e-3, "Euclid: 3 of 7 held until the next hit");
  s.role = "lead";
  preset(s, t.key);
  const auto m1 = make(s, t), m2 = make(s, t);
  check(!m1.empty() && inKey(m1) && m1.size() == m2.size(), "melody stays in the key and is the same for the same settings");
  s.role = "pad";
  preset(s, t.key);
  s.ch.prog = "c:pop";
  s.ch.ext = "tri";
  const auto cl = laneFor(s, t, nullptr);
  check(cl.size() == 4 && cl[0].b == 8 && pr::chordName(cl[0].r, cl[0].q) == "C" && pr::chordName(cl[2].r, cl[2].q) == "Am", "Chords: I V vi IV on the song's lane at the clip's place");
  t.lane = cl;
  s.role = "sub";
  preset(s, t.key);
  bool roots = true;
  for (auto& n : make(s, t)) roots &= n.p % 12 == cl[(size_t)(n.s / 4)].r;
  check(roots, "the bass follows the song's chords");
  check(std::fabs(lenFrom(lenTo(3.5, .25), .25) - 3.5) < 1e-6 && lenText(lenFrom(1, .25), .25) == "4 bars" && lenText(.05, .25) == "5%", "note length: 5% of a step to 4 bars");
  // settings survive a round trip as text
  s.kit[2].hits = 9; s.ch.voi = "drop2"; s.eu.res = 1 / 6.0;
  check(toJson(fromJson(Json::parse(toJson(s).dump()), State())).dump() == toJson(s).dump(), "a preset reads back as it was saved");
  {  // steps set by hand, busy and loose
    State b = fresh(t.key);
    Eu& hat = b.kit[2];
    const auto even = pattern(hat);
    setStep(hat, 1, !even[1]);
    auto by = pattern(hat);
    check(hat.hand && by[1] != even[1] && hat.hits == (int)std::count(by.begin(), by.end(), true), "a step set by hand changes that step only");
    setTurn(hat, hat.rot + 1);
    const auto turned = pattern(hat);
    bool moved = true;
    for (size_t i = 0; i < 16; ++i) moved &= turned[(i + 1) % 16] == by[i];
    check(moved, "a turn moves the steps set by hand");
    setSteps(hat, 20);
    check(pattern(hat).size() == 20 && !pattern(hat)[19] && pattern(hat)[5] == turned[5], "more steps keep them");
    check(toJson(fromJson(Json::parse(toJson(b).dump()), State())).dump() == toJson(b).dump() && pattern(fromJson(Json::parse(toJson(b).dump()), State()).kit[2]) == pattern(hat), "a preset keeps steps set by hand");
    const auto mine = pattern(hat);
    const int kick = b.kit[0].hits, perc = b.kit[4].hits;
    setBusy(b, 1);
    check(pattern(hat) == mine && b.kit[0].hits == kick && b.kit[4].hits > perc, "busy adds percussion, the kick and the steps set by hand stay");
    const auto pc = pattern(b.kit[4]);
    int other = 0;
    for (uint32_t i = 2; i < 6; ++i) { vary(b, i * 7919u); other += pattern(b.kit[4]) != pc; }
    check(pattern(hat) == mine && b.kit[0].hits == kick && other > 1, "so they do in a new take");
    setHits(hat, 5);
    by = pattern(hat);
    check(!hat.hand && std::count(by.begin(), by.end(), true) == 5, "Hits spreads them evenly again");
    int off = 0;
    for (const char* id : {"kit", "sub", "lead", "pad"}) {
      State k2 = fresh(t.key);
      k2.role = id;
      preset(k2, t.key);
      setLoose(k2, .6);
      for (double x : {0., .5, 1.}) {
        setBusy(k2, x);
        if (std::fabs(busy(k2) - x) > .2 || std::fabs(loose(k2) - .6) > 1e-6) ++off;
        const auto n = make(k2, t);
        if (n.empty()) ++off;
        for (auto& g : n) off += g.s < -1e-9 || g.s + g.l > t.len + .02;
      }
    }
    check(!off, "busy and loose read back what was set and stay in the clip, for every kind (" + std::to_string(off) + ")");
  }
  // Match: two bars of A minor / F, then the key moves to E major
  std::vector<pr::Note> src;
  auto chord = [&](double b, std::vector<int> ps) { for (int p : ps) { pr::Note n; n.s = b; n.l = 4; n.p = p; src.push_back(n); } };
  for (int i = 0; i < 4; ++i) { chord(i * 16, {57, 60, 64}); chord(i * 16 + 4, {53, 57, 60}); chord(i * 16 + 8, {55, 59, 62}); chord(i * 16 + 12, {57, 60, 64}); }
  for (int i = 4; i < 8; ++i) { chord(i * 16, {52, 56, 59}); chord(i * 16 + 4, {57, 61, 64}); chord(i * 16 + 8, {59, 63, 66}); chord(i * 16 + 12, {52, 56, 59}); }
  const Heard h = hearNotes(src, 0, 0, 128);
  const Found f = find(h, 1, false);
  check(f.keys.size() == 32 && f.keys[2].minor && f.keys[2].r == 9 && !f.keys[28].minor && f.keys[28].r == 4, "Match hears the key change (" + keyText(f) + ")");
  check(f.chords.size() == 32 && pr::chordName(f.chords[1].r, f.chords[1].q) == "F" && pr::chordName(f.chords[30].r, f.chords[30].q) == "B", "Match hears a chord per bar");
  Audio a;
  a.sr = 44100;
  a.ch.assign(1, {});
  for (auto& c : std::vector<std::vector<int>>{{57, 60, 64}, {53, 57, 60}, {55, 59, 62}, {60, 64, 67}})
    for (size_t i = 0; i < 88200; ++i) {
      double v = 0;
      for (int p : c) for (int o = 1; o < 4; ++o) v += .1 / o * std::sin(2 * kPi * 440 * std::pow(2, (p - 69) / 12.0) * o * (double)i / 44100);
      a.ch[0].push_back((float)v);
    }
  const Found fa = find(hearAudio(a, 0, 16, [](double sec) { return sec * 2; }), 1, false);
  std::string names;
  for (auto& c : fa.chords) names += pr::chordName(c.r, c.q) + " ";
  check(names == "Am F G C ", "Match hears the chords of audio (" + names + ")");
  for (const char* mk : {"pad", "keys", "stab", "bass", "ctr"}) {
    s.tab = Match;
    s.ma.make = mk;
    Target q = t;
    q.start = 0;
    q.len = 16;
    q.lane.clear();
    Heard hh = hearNotes({src.begin(), src.begin() + 6}, 0, 0, 16);  // it rests in the second half
    const auto n = make(s, q, &hh);
    check(!n.empty() && inKey(n), std::string("Match makes a ") + mk + " in the key (" + std::to_string(n.size()) + " notes)");
  }
  // Change
  std::vector<pr::Note> cn(4);
  for (int i = 0; i < 4; ++i) { cn[(size_t)i].s = i; cn[(size_t)i].l = .5; cn[(size_t)i].p = 60 + i; }
  auto c2 = cn;
  for (auto& c : changes()) { auto x = cn; check(change(x, {}, c.id, 0, 4, .25, 60, t.key, 3) == 4, std::string("Change: ") + c.name); }
  change(c2, {1}, "up", 0, 4, .25, 60, t.key, 1);
  check(c2[1].p == 73 && c2[0].p == 60, "Change works on the selected notes only");

  // ---- the window, on a song
  Rig r((root / "gen-state").string(), out);
  AiServices* ai = r.app->ai();
  check(r.app->newSong("empty"), "a new song for Generate");
  song::Song* S = ai->bridge.song();
  if (!S) S = r.app->arrangement()->song();
  ai->bridge.addDevice(-2, "poly");
  S = ai->bridge.song();
  int tr = -1;
  for (int i = 0; i < (int)S->tracks.size(); ++i) if (S->tracks[(size_t)i].kind != "audio" && !S->tracks[(size_t)i].bus && !S->tracks[(size_t)i].group) tr = i;
  const std::string clip = S->addMidiClip(tr, 8, 8);
  pr::Note one;
  one.s = 1; one.p = 50;
  S->setClipNotes(clip, {one}, false);
  r.app->arrangement()->edited(true);
  r.settle();
  double from = -1;
  bool on = false;
  ai->bridge.openClip = [clip] { return clip; };
  ai->bridge.selectedNotes = [] { return std::vector<int>(); };
  ai->bridge.play = [&](double b) { from = b; on = true; };
  ai->bridge.stop = [&] { on = false; };
  ai->bridge.playing = [&] { return on; };
  ui::View* g = ai->openGenerate();
  r.settle();
  std::string item;  // menu entries take no focus
  std::function<ui::View*(ui::View*, const std::string&)> part = [&](ui::View* v, const std::string& w) -> ui::View* {
    if (v->hidden()) return nullptr;
    if (v->describe().rfind(w, 0) == 0 && (v->canFocus() || w == item)) return v;
    for (auto& c : v->children()) if (ui::View* x = part(c.get(), w)) return x;
    return nullptr;
  };
  auto press = [&](ui::View* in, const std::string& w) {
    ui::View* v = in ? part(in, w) : nullptr;
    if (!v) { check(false, "there is a button " + w); return; }
    const SkRect b = v->winRect();
    PointerEvent e{};
    e.x = b.centerX() * r.win().theme().zoom; e.y = b.centerY() * r.win().theme().zoom; e.clicks = 1;
    for (auto kind : {PointerEvent::Move, PointerEvent::Down, PointerEvent::Up}) { e.kind = kind; r.win().pointer(e); }
    r.settle(.2);
  };
  auto notes = [&] { return S->clipNotes(clip); };
  auto steps = [&] { return S->history().undoSteps().size(); };
  r.shot("generate-drums");
  const size_t s0 = steps();
  // live: a change is in the clip and heard without Play, all of it one undo step, until Apply or closing
  check(notes().size() == 1 && !on && steps() == s0, "opening the window changes nothing");
  std::function<ui::View*(ui::View*, const std::string&)> named = [&](ui::View* v, const std::string& w) -> ui::View* {  // also what takes no focus
    if (v->hidden()) return nullptr;
    if (v->describe() == w || (v->describe() == "Slider" && static_cast<ui::Slider*>(v)->name() == w)) return v;
    for (auto& c : v->children()) if (ui::View* x = named(c.get(), w)) return x;
    return nullptr;
  };
  auto clickAt = [&](ui::View* v, float fx, float fy, int clicks = 1) {
    if (!v) { check(false, "there is something to click"); return; }
    const SkRect b = v->winRect();
    PointerEvent e{};
    e.x = (b.left() + b.width() * fx) * r.win().theme().zoom; e.y = (b.top() + b.height() * fy) * r.win().theme().zoom; e.clicks = clicks;
    for (auto kind : {PointerEvent::Move, PointerEvent::Down, PointerEvent::Up}) { e.kind = kind; r.win().pointer(e); }
    r.settle(.2);
  };
  check(g->winRect().bottom() <= r.win().size().height() && g->winRect().width() > 990, "the window is wide and all of it is on the screen");
  clickAt(named(g, "Snare"), .5f, .5f);
  check(notes().size() == 1 && !on && named(g, "Snare length"), "looking at another drum changes nothing, and its own settings show");
  press(g, "New take");
  check(from == 8 && on && notes().size() > 20 && S->loopOn && S->loopA == 8 && S->loopB == 16, "a change goes into the clip at once and plays in its loop");
  check(steps() == s0 + 1, "it is one undo step");
  const auto before = notes();
  press(g, "New take");
  r.settle(.4);
  check(steps() == s0 + 1 && notes().size() && (notes().size() != before.size() || !std::equal(before.begin(), before.end(), notes().begin(), [](auto& x, auto& y) { return x.s == y.s && x.p == y.p; })), "the next change is heard too, still one undo step");
  r.shot("generate-playing");
  {  // a slider that is still held: the clip follows it
    std::function<ui::View*(ui::View*)> hits = [&](ui::View* w) -> ui::View* {
      if (w->hidden()) return nullptr;
      if (w->describe() == "Slider" && static_cast<ui::Slider*>(w)->name() == "Hits") return w;
      for (auto& k : w->children()) if (ui::View* f = hits(k.get())) return f;
      return nullptr;
    };
    ui::View* v = hits(g);
    check(v != nullptr, "there is a Hits slider");
    if (v) {
      const SkRect b = v->winRect();
      const float z = r.win().theme().zoom;
      const auto was = notes();
      PointerEvent e{};
      e.x = b.left() + 4; e.y = b.centerY(); e.x *= z; e.y *= z; e.clicks = 1;
      for (auto kind : {PointerEvent::Move, PointerEvent::Down}) { e.kind = kind; r.win().pointer(e); }
      e.kind = PointerEvent::Move;
      for (int i = 1; i <= 6; ++i) { e.x = (b.left() + 4 + b.width() * .12f * (float)i) * z; r.win().pointer(e); r.settle(.05); }
      check(notes().size() != was.size(), "the clip follows a slider while it is held");
      e.kind = PointerEvent::Up;
      r.win().pointer(e);
      r.settle(.2);
      check(steps() == s0 + 1, "the whole drag is in the same undo step");
    }
  }
  {  // takes: back and forth
    const auto now = notes();
    auto like = [](const std::vector<pr::Note>& a, const std::vector<pr::Note>& b) { return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](auto& x, auto& y) { return x.s == y.s && x.p == y.p && x.l == y.l; }); };
    check(r.find(g, "Take 3 of 3") != nullptr, "every new take is counted");
    press(g, "◀");
    r.settle(.2);
    check(r.find(g, "Take 2 of 3") && !like(notes(), now), "the take before is back in the clip");
    press(g, "▶");
    r.settle(.2);
    check(r.find(g, "Take 3 of 3") && like(notes(), now), "and the next one, as it was left");
    press(g, "Before");
    check(notes().size() == 1 && notes()[0].p == 50 && on, "Before: the clip as it was, while it plays on");
    r.shot("generate-before");
    press(g, "After");
    check(like(notes(), now) && steps() == s0 + 1, "After: the new notes again, still one undo step");
    clickAt(named(g, "Keep my notes"), .5f, .5f);
    check(notes().size() == now.size() + 1, "Keep my notes adds to the clip's own note");
    clickAt(named(g, "Keep my notes"), .5f, .5f);
    check(like(notes(), now), "and without it they are replaced");
    // a step by hand: the kick's second one
    auto kicks = [&] { std::vector<double> v; for (auto& n : notes()) if (n.p == 36) v.push_back(n.s); return v; };
    const size_t k0 = kicks().size();
    clickAt(named(g, "steps"), 1.5f / 16, .5f);
    check(kicks().size() == k0 + 2, "a click on a step sets it, in both bars");
    clickAt(named(g, "steps"), 1.5f / 16, .5f);
    check(kicks().size() == k0, "another click takes it away");
    // the pad: more to the right, looser at the top
    const size_t n0 = notes().size();
    clickAt(named(g, "Busy and loose"), .98f, .9f);
    const size_t n1 = notes().size();
    clickAt(named(g, "Busy and loose"), .02f, .9f);
    check(n1 > n0 && notes().size() < n0, "the pad: busy has more notes than calm (" + std::to_string(notes().size()) + ", " + std::to_string(n0) + ", " + std::to_string(n1) + ")");
    clickAt(named(g, "Busy and loose"), .5f, .05f);
    int late = 0;
    for (auto& n : notes()) late += std::fabs(n.s * 4 - std::round(n.s * 4)) > 1e-3;
    r.shot("generate-loose");
    check(late > 5 && steps() == s0 + 1, "at the top the notes are off the grid (" + std::to_string(late) + ")");
    clickAt(named(g, "Busy and loose"), .5f, .5f, 2);
    press(g, "▸ More");
    check(named(g, "Turn") && g->winRect().bottom() <= r.win().size().height(), "More shows the rest, and the window stays on the screen");
    r.shot("generate-more");
    press(g, "▾ Less");
    check(!named(g, "Turn"), "Less hides it");
  }
  const auto kept = notes();
  press(g, "■ Stop");
  check(!on && notes().size() == kept.size() && steps() == s0 + 1, "Stop ends the sound, the notes stay");
  press(g, "New take");
  check(!on && steps() == s0 + 1, "after Stop a change is written but stays silent");
  press(g, "▶ Play");
  check(on, "Play plays it again");
  r.settle(.4);
  on = false;  // the song's own Stop
  r.settle(.6);
  check(part(g, "▶ Play") && notes().size() > 1, "the song's Stop leaves the notes");
  r.win().focus(g);
  auto shut = [&] {
    KeyEvent k{};
    k.key = fn::Key::Escape;
    g->key(k);
    r.settle(.3);
  };
  ui::View* menu = nullptr;
  auto open = [&](const std::string& b) { press(g, b); menu = r.win().topLayer() != g ? r.win().topLayer() : nullptr; return menu; };
  auto choose = [&](const std::string& w) { item = w; press(menu, w); item.clear(); };
  auto kind = [&](const std::string& w) { open("Make: "); choose(w); };
  auto reopen = [&] { g = ai->openGenerate(); r.settle(.3); };
  shut();
  check(!r.win().hasLayer(ai->generateView) && notes().size() == 1 && notes()[0].p == 50 && !S->loopOn && steps() == s0, "closing without Apply puts the clip and the loop back");
  reopen();
  press(g, "New take");
  S->setBpm(99);  // another edit meanwhile
  press(g, "New take");
  r.settle(.4);
  shut();
  check(!on && notes().size() == 1 && S->bpm == 99 && !S->loopOn, "an edit made meanwhile stays, the clip goes back");
  reopen();
  press(g, "New take");
  check(on && notes().size() > 1, "live again");
  r.win().closeLayer(g);  // closed from outside, not by its own button
  r.settle(.2);
  r.waitJobs(5);
  check(!on && notes().size() == 1 && notes()[0].p == 50, "closed by something else, the clip goes back and the sound ends as well");
  reopen();
  const size_t s1 = steps();
  kind("Chords");
  r.settle(.3);
  r.shot("generate-chords");
  check(on && notes().size() > 4 && S->chords().empty(), "another kind is heard at once; the song's chords wait for Apply");
  press(g, "Apply");
  check(!r.win().hasLayer(ai->generateView), "Apply closes the window");
  check(!on && notes().size() > 4 && !S->loopOn && steps() == s1 + 1 && !S->chords().empty() && S->chords()[0].b == 8, "Apply keeps the notes, gives the loop back and writes the song's chords, one undo step");
  check(ai->bridge.undo() && notes().size() == 1 && S->chords().empty(), "one undo takes all of it back");
  reopen();
  // Change is live as well
  kind("Edit");
  const size_t s2 = steps();
  press(g, "Octave up");
  check(notes().size() == 1 && notes()[0].p == 62 && on && steps() == s2 + 1, "a button of Change is in the clip and heard at once");
  press(g, "Octave up");
  check(notes()[0].p == 74 && steps() == s2 + 1, "the next one joins it");
  shut();
  check(notes()[0].p == 50 && steps() == s2 && !on, "closing takes both back");
  reopen();
  press(g, "Octave up");
  press(g, "Apply");
  check(notes()[0].p == 62 && steps() == s2 + 1 && !r.win().hasLayer(ai->generateView), "Apply keeps what Change did");
  ai->bridge.undo();
  reopen();
  kind("Chords");
  press(g, "New take");
  press(g, "Apply");
  check(notes().size() > 4 && !r.win().hasLayer(ai->generateView), "Apply without a change writes what the picture shows");
  const auto stored = notes();
  reopen();
  // Match, with audio
  S->setBpm(120);
  const std::string wav = S->addAudio(a.ch[0], {}, a.sr, names);
  int at = -1;
  const std::string ac = S->addAudioClip(-1, wav, 8, "Vocals", &at);
  r.app->arrangement()->edited(true);
  int asked = 0;
  ai->bridge.hearClip = [&](const std::string& id, std::function<void(Audio)> done) { asked += id == ac; done(a); };
  kind("Follow");
  if (part(g, "Listen to: Vocals")) check(true, "Match picks the clip that plays at the same time");
  else check(false, "Match picks the clip that plays at the same time");
  r.waitJobs();
  check(asked == 1 && (r.find(g, "Bars 3–6: C major") || r.find(g, "Bars 3–6: A minor")) && !ai->generated.empty(), "Match listens once and says the key");
  r.shot("generate-match");
  kind("Melody");
  r.shot("generate-melody");
  // own presets
  open("⋯");
  choose("Save as my preset");
  auto* nf = static_cast<ui::TextField*>(part(g, "Name of your preset"));
  if (nf) nf->setValue("My hook");
  press(g, "Save");
  check(nf && part(g, "Sound: My hook"), "own preset saved and shown");
  open("Sound: My hook");
  r.shot("generate-instruments");
  choose("Pluck");
  check(part(g, "Sound: Pluck") != nullptr, "an instrument replaces it");
  open("Sound: Pluck");
  choose("My hook");
  check(part(g, "Sound: My hook") != nullptr, "the own preset is in the menu and loads");
  kind("Bass");
  r.shot("generate-bass");
  kind("Edit");
  r.shot("generate-edit");
  const auto w0 = notes();
  press(g, "Octave up");
  check(notes().size() == w0.size() && notes()[0].p == w0[0].p + 12, "Change: Octave up writes into the clip");
  kind("Drums");
  press(g, "Cancel");
  check(!r.win().hasLayer(g) && notes().size() == stored.size() && notes()[0].p == stored[0].p && !on, "the Cancel button puts the clip back as well");
  g = ai->openGenerate();
  r.settle();
  check(g == ai->openGenerate() && part(g, "Style: House"), "Generate opens once and keeps its settings");
  r.closeAll();
}

// Unmix (ai/unmix.h): the order, parts that add up to the song, and a split beside the app that can never take it down
void unmixTest(const std::string&, const fs::path& root) {
  using V = std::vector<int>;
  check(unmixOrder() == V{kVocals, kDrums, kKick, kSnare, kToms, kBass, kGuitar, kPiano, kHorns, kStrings, kSynth, kOther} &&
            unmixOrder({kHorns, kVocals, kSnare, kHorns, 99}) == V{kHorns, kVocals, kDrums, kKick, kSnare, kToms, kBass, kGuitar, kPiano, kStrings, kSynth, kOther},
        "the usual order has the horns after the band, the kit under Drums; an own order keeps every part, and Other last");
  auto models = [](const std::vector<bool>& keep, int q, const V& order) { std::string s; for (auto& k : unmixPlan(keep, q, order)) s += k.model + " "; return s; };
  const V first{kHorns, kVocals, kDrums, kBass, kGuitar, kPiano};
  check(models({}, 0, {}) == "n6 wind " && models({}, 1, {}) == "sw6 wind " && models({}, 1, first) == "wind sw6 " && models({}, 2, first) == "wind fis sw6 " && models({}, 2, {}) == "sw6 wind fis sw6 ",
        "Fast, Balanced and High use their own models: " + models({}, 2, {}));
  check(models({false, true, false, false, false, false, true}, 1, {}) == "sw6 " && models({false, true, false, false, false, false, true}, 2, {}) == "fis " &&
        models({false, false, false, false, false, false, true}, 1, first).empty() && models({false, false, false, false, false, true, false}, 1, first) == "sw6 wind ", "parts that are not ticked cost no work of their own");
  {  // drums moved to the top: alone first, the rest of the band in one pass without them, the horns without both
    const auto p = unmixPlan({}, 1, {kDrums, kVocals, kBass, kGuitar, kPiano, kHorns});
    check(p.size() == 3 && p[0].parts == V{kDrums} && p[0].minus.empty() && p[1].parts == V{kVocals, kBass, kGuitar, kPiano} && p[1].minus == V{kDrums} &&
          p[2].model == "wind" && p[2].minus == V{kDrums, kVocals, kBass, kGuitar, kPiano}, "a part that is moved up is taken out before the others hear the song");
    const auto q = unmixPlan({}, 1, {kVocals, kHorns, kDrums, kBass, kGuitar, kPiano});
    check(q.size() == 3 && q[1].parts == V{kHorns} && q[1].minus == V{kVocals} && q[2].minus == V{kVocals, kHorns}, "the horns between the vocals and the band");
    check(unmixPlan({}, 2, {kVocals, kDrums, kBass, kGuitar, kPiano, kHorns}).size() == 4, "the usual order given by hand is the usual plan");
  }
  {  // kick and snare come out of Drums, strings out of the same pass as the horns
    std::vector<bool> k(kUnmixParts, false);
    k[kKick] = k[kSnare] = true;
    const auto p = unmixPlan(k, 1);
    check(p.size() == 2 && p[0].parts == V{kDrums} && p[1].parts == V{kKick, kSnare} && p[1].from == kDrums && p[1].minus.empty(), "the kit: the drums first, then kick and snare out of them");
    k.assign(kUnmixParts, true);
    const auto q = unmixPlan(k, 2);
    check(q.size() == 5 && q[1].parts == V{kHorns, kStrings, kSynth} && q[2].model == "fis" && q[2].minus == V{kHorns, kStrings, kSynth} && q[4].from == kDrums, "all twelve in High: five passes");
    SplitWant w;
    w.keep = k;
    check(modelsFor(w).size() == 7 && modelsFor(w)[1]->key == "wind", "each instrument has a file of its own");
    {  // the work looks for each half of an instrument where unpacking puts it
      const fs::path place = root / "models-paths";
      fs::remove_all(place);
      ModelStore store(place.string(), nullptr);
      const StemModel &wind = *stemModel("wind"), &kick = *stemModel("kick");
      std::map<std::string, std::string> at;
      for (auto& [k, p] : modelPaths(store, {&wind, &kick, stemModel("sw6")})) at[k] = p;
      auto lay = [&](const std::string& name, size_t n) {
        fs::create_directories(fs::path(name).parent_path());
        std::ofstream(name).put('x');
        fs::resize_file(name, n);
      };
      lay(at["trunk"] + "/trunk.bin", 52657544);
      lay(at["trunk"] + "/trunk.onnx", 9);
      lay(at["kick"] + "/head.bin", 24729616);
      lay(at["kick"] + "/head.onnx", 9);
      check(at.size() == 4 && haveModel(store, kick) && !haveModel(store, wind), "what instruments share is looked for where it is put: " + at["trunk"]);
      fs::remove_all(place);
    }
  }
  { SplitWant w; w.quality = 2; check(modelsFor(w).size() == 3, "a model that works twice is downloaded once"); }
  // stand-in models: each gives a fixed share of what it hears, so the outcome is known
  Audio in = tone(220, 9, .4, 44100, 1500);
  for (size_t i = 0; i < in.frames(); ++i) in.ch[1][i] *= .6f;
  std::vector<std::string> opened;
  const ModelOpen open = [&](const StemModel& m, const std::vector<bool>& keep, std::string&) -> ModelRun {
    opened.push_back(m.key);
    return [&m, want = std::count(keep.begin(), keep.end(), true)](const std::vector<std::pair<std::string, const Tensor*>>& x, std::vector<Tensor>& o, std::string&) {
      if (m.wind) {  // a mask of a quarter
        Tensor t = *x[0].second;
        for (size_t i = 0; i < t.data.size(); i += 2) { t.data[i] = .25f; t.data[i + 1] = 0; }
        o.assign((size_t)want, t);  // one for each instrument that is asked for
        return true;
      }
      if (m.fission) {
        Tensor t;
        {  // a mask of a tenth for every stem and both channels
          const size_t n = x[0].second->count() / 4;
          double q[4] = {};  // the song's right side is .6 of its left: real and imaginary of one side stand together
          for (size_t i = 0; i < 4 * n; ++i) q[i / n] += (double)x[0].second->data[i] * x[0].second->data[i];
          const bool sides = q[0] + q[1] > 0 && std::fabs((q[2] + q[3]) / (q[0] + q[1]) - .36) < 1e-3;
          const bool right = x[1].first == "mel" && x[1].second->shape == std::vector<int64_t>{1, 800, 128} && sides;
          t.shape = {1, 16, x[0].second->shape[2], x[0].second->shape[3]};
          t.data.assign(16 * n, 0.f);
          if (right) std::fill(t.data.begin(), t.data.begin() + (long)(8 * n), .1f);
        }
        o = {t};
        return true;
      }
      for (int k = 0; k < 2; ++k) {  // every stem a tenth
        Tensor t;
        t.shape = {1, m.ns, 2, x[0].second->shape[2], x[0].second->shape[3]};
        for (int s = 0; s < m.ns; ++s) for (float v : x[(size_t)k].second->data) t.data.push_back(v * .1f);
        o.push_back(std::move(t));
      }
      return true;
    };
  };
  std::string err;
  std::atomic<bool> no{false};
  for (int q : {1, 2}) {
    std::vector<Audio> o;
    opened.clear();
    SplitWant w;
    w.quality = q;
    int last = -1;
    const bool ok = runSplit(w, in, open, o, [&](int k, int, double) { last = std::max(last, k); }, no, err);
    auto share = [&](int part) { double a = 0, b = 0; for (size_t i = 44100; i < in.frames() - 44100; ++i) { a += (double)o[(size_t)part].ch[1][i] * in.ch[1][i]; b += (double)in.ch[1][i] * in.ch[1][i]; } return a / b; };
    check(ok && opened.front() == "sw6" && opened.size() == (q == 1 ? 2u : 4u) && last == (int)opened.size() - 1, "quality " + std::to_string(q) + ": the models run in order " + err);
    if (!ok) continue;
    const double band = q == 1 ? .1 : .0875;  // High hears the band again without the horns
    check(std::fabs(share(kHorns) - .125) < 1e-3 && std::fabs(share(kVocals) - band) < 1e-3 && std::fabs(share(kDrums) - band) < 1e-3 && std::fabs(share(kPiano) - band) < 1e-3 && o[kOther].ch.empty(),
          "the horns are heard without the band, and in High the band without the horns");
    w.keep.assign(kUnmixParts, false);
    w.keep[kHorns] = true;
    o.clear();
    check(runSplit(w, in, open, o, [](int, int, double) {}, no, err) && std::fabs(share(kHorns) - .125) < 1e-3 && o[kVocals].ch.empty() && o[kDrums].ch.empty(), "only the horns: as clean, and the band stays in Other");
  }
  {  // own order, in sound: drums first (a tenth), then vocals a tenth of the nine that are left; every part still adds up
    std::vector<Audio> o;
    SplitWant w;
    w.order = {kDrums, kVocals, kBass, kGuitar, kPiano, kHorns};
    const bool ok = runSplit(w, in, open, o, [](int, int, double) {}, no, err);
    auto share = [&](int part) { double a = 0, b = 0; for (size_t i = 44100; i < in.frames() - 44100; ++i) { a += (double)o[(size_t)part].ch[1][i] * in.ch[1][i]; b += (double)in.ch[1][i] * in.ch[1][i]; } return a / b; };
    check(ok && std::fabs(share(kDrums) - .1) < 1e-3 && std::fabs(share(kVocals) - .09) < 1e-3 && std::fabs(share(kHorns) - .25 * (1 - .1 - 4 * .09)) < 1e-3, "own order: each pass hears the song without the parts above it " + err);
  }
  {  // what Stem Fission listens to, against the numbers of Meta's own code (the middle and both ends)
    std::vector<float> x(44100);
    for (int i = 0; i < 44100; ++i) { const double t = i / 44100.; x[(size_t)i] = (float)(.3 * std::sin(2 * M_PI * 220 * t) + .1 * std::sin(2 * M_PI * (500 * t + 3000 * t * t))); }
    const auto m = fissionMel(x.data(), x.size());
    const struct { int t, b; double v; } want[] = {{0, 5, 1.9825997}, {0, 90, -1.0614891}, {50, 7, 2.5550613}, {50, 70, -3.6670433}, {99, 3, 1.6857418}, {99, 100, -.8760442}};
    double off = m.size() == 12800 ? 0 : 9;
    for (auto& w : want) if (off < 9) off = std::max(off, std::fabs(m[(size_t)w.t * 128 + (size_t)w.b] - w.v));
    check(off < 1e-3, "Stem Fission hears the song as it does in Meta's own program, off by " + std::to_string(off));
  }
  {  // the kit, in sound: drums a tenth of the song, kick and snare a quarter of the drums each, Drums keeps the other half
    std::vector<Audio> o;
    SplitWant w;
    w.keep.assign(kUnmixParts, false);
    w.keep[kDrums] = w.keep[kKick] = w.keep[kSnare] = w.keep[kStrings] = true;
    const bool ok = runSplit(w, in, open, o, [](int, int, double) {}, no, err);
    auto share = [&](int part) { double a = 0, b = 0; for (size_t i = 44100; i < in.frames() - 44100; ++i) { a += (double)o[(size_t)part].ch[1][i] * in.ch[1][i]; b += (double)in.ch[1][i] * in.ch[1][i]; } return a / b; };
    check(ok && std::fabs(share(kKick) - .025) < 1e-3 && std::fabs(share(kSnare) - .025) < 1e-3 && std::fabs(share(kDrums) - .05) < 1e-3 && std::fabs(share(kStrings) - .125) < 1e-3 && o[kToms].ch.empty() && o[kHorns].ch.empty(),
          "kick and snare are taken out of Drums, and all still add up " + err);
    w.keep[kDrums] = false;
    o.clear();
    check(runSplit(w, in, open, o, [](int, int, double) {}, no, err) && std::fabs(share(kKick) - .025) < 1e-3 && o[kDrums].ch.empty(), "only the kick: what is left of the drums stays in Other");
  }
  // memory: the rule, and what this computer says
  const uint64_t G = 1ull << 30;
  check(!tooMuch(5 * G, 4 * G, 16 * G) && tooMuch(10 * G, 4 * G, 16 * G) && tooMuch(1 * G, G / 2, 16 * G) && !tooMuch(9 * G, 0, 0), "a split that takes too much memory, or leaves too little, has to stop");
  check(physicalMemory() > G / 2 && freeMemory() > 0 && freeMemory() <= physicalMemory(), "this computer's memory is known");
  // beside the app: this test is the program that is started
  const std::string me = ownProgram();
  {
    std::string got;
    int code = -9;
    {
      std::atomic<bool> end{false};
      Child c;
      const bool on = c.start({me, "--split-work", (root / "nothing-here").string()}, "", [&](const std::string& l) { got = l; }, [&](int k) { code = k; end = true; });
      while (on && !end) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    check(code == 1 && got.rfind("error ", 0) == 0, "a split without an order says so and ends (" + got + ")");
  }
  std::vector<Audio> o;
  const std::string work = (root / "split-work-t").string();
  SplitWant n4;
  n4.key = "n4";
  check(!runSplitApart(me, work, n4, {"/no/such/runtime", {{"n4", "/no/such/model"}}}, in, o, [](int, int, double) {}, no, err) && !err.empty() && !fs::exists(work),
        "a split that fails is a message, and its files are gone: " + err);
#if !defined(_WIN32)
  check(!runSplitApart("/bin/false", work, n4, {}, in, o, [](int, int, double) {}, no, err) && err.find("your song are fine") != std::string::npos, "a split that crashes leaves the app alone: " + err);
  std::atomic<bool> stop{false};
  std::thread later([&] { std::this_thread::sleep_for(std::chrono::milliseconds(300)); stop = true; });
  const fs::path slow = root / "slow.sh";
  { std::ofstream f(slow); f << "#!/bin/sh\nexec sleep 30\n"; }
  fs::permissions(slow, fs::perms::owner_all);
  const auto t0 = std::chrono::steady_clock::now();
  check(!runSplitApart(fs::absolute(slow).string(), work, n4, {}, in, o, [](int, int, double) {}, stop, err) && err == "stopped" && ms(t0) < 3000, "Stop ends it at once (" + std::to_string((int)ms(t0)) + " ms) " + err);
  later.join();
#endif
}

// Connect Claude: the whole line, as Claude walks it: MCP messages, the port with its token, a tool in the app, one undo step.
void connectTest(const std::string& dir, const std::string& out) {
  Rig r(dir, out);
  AiServices* ai = r.app->ai();
  check(r.app->newSong("empty"), "a new song for Claude");
  r.settle();
  const std::string folder = ai->connectClaude();
  check(ai->claude && ai->claude->isOpen(), "connect: the app listens");
  auto call = [&](const std::string& n, const Json& in, std::string& text) { bool ok = false; return linkAsk(folder, n, in, text, ok) && ok; };
  // as Claude's side does it, from its own thread; the app answers on this one
  auto send = [&](const std::string& line) {
    std::string reply;
    std::atomic<bool> done{false};
    std::thread t([&] { reply = mcpReply(line, folder, call); done = true; });
    while (!done) { r.waitJobs(5); ai->jobs.pump(); std::this_thread::sleep_for(std::chrono::milliseconds(2)); }
    t.join();
    return Json::parse(reply);
  };
  const Json init = send(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18"}})");
  check(init.find("result") && init.find("result")->get("protocolVersion") == "2025-06-18", "connect: initialize");
  const Json list = send(R"({"jsonrpc":"2.0","id":2,"method":"tools/list"})");
  const Json* tools = list.find("result") ? list.find("result")->find("tools") : nullptr;
  check(tools && tools->a.size() > 5, "connect: Claude sees the tools");
  const size_t before = r.app->arrangement()->song()->history().undoSteps().size();
  const Json got = send(R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"get_song","arguments":{}}})");
  const Json* res = got.find("result");
  check(res && !res->find("isError")->boolean() && res->find("content")->a[0].get("text").find("bpm") != std::string::npos, "connect: Claude reads the song");
  check(!ai->assistant.busy() && r.app->arrangement()->song()->history().undoSteps().size() == before, "connect: reading changes nothing");
  check(mcpReply(R"({"jsonrpc":"2.0","method":"notifications/initialized"})", folder, call).empty(), "connect: a notification gets no answer");
  // a wrong token gets nothing
  { std::ifstream in(folder + "/link.json"); Json j = Json::parse(std::string((std::istreambuf_iterator<char>(in)), {}));
    fs::create_directories(folder + "/wrong");
    j.set("token", "no");
    std::ofstream(folder + "/wrong/link.json") << j.dump();
    std::string text; bool ok = false;
    check(!linkAsk(folder + "/wrong", "get_song", Json::object(), text, ok), "connect: a wrong token gets no answer"); }
  check(writeExtension(out + "/Fortuan.mcpb", folder, "/x/Fortuan", "1.871"), "connect: the extension is written");
  ai->openConnect();
  r.settle();
  check(ai->connectView && r.find(ai->connectView, "Add to Claude"), "connect: the window offers Add to Claude");
  r.shot("connect-claude");
  // chat here: a stand-in for Claude Code, the lines it prints, one answer in the chat
  {
    const PlanLine a = planLine(R"({"type":"assistant","session_id":"s1","message":{"content":[{"type":"text","text":"Hello"},{"type":"tool_use","name":"x"}]}})");
    check(a.session == "s1" && a.texts.size() == 1 && a.texts[0] == "Hello" && !a.done, "chat: what Claude says");
    const PlanLine e = planLine(R"({"type":"result","subtype":"success","is_error":true,"result":"Please run /login"})");
    check(e.done && e.error == "Please run /login", "chat: an error is said");
    check(planSignedIn(R"({"loggedIn": true})") && !planSignedIn("{}"), "chat: signed in or not");
    const auto args = planArgs("claude", "c.json", "sys", "s1", "");
    check(std::find(args.begin(), args.end(), "--strict-mcp-config") != args.end() && args.back() == "s1", "chat: only Fortuan's tools, same conversation");
#ifndef _WIN32
    const std::string fake = fs::absolute(out + "/claude").string();
    std::ofstream(fake) << "#!/bin/sh\ncat > /dev/null\necho '{\"type\":\"assistant\",\"session_id\":\"s2\",\"message\":{\"content\":[{\"type\":\"text\",\"text\":\"On it\"}]}}'\necho '{\"type\":\"result\",\"subtype\":\"success\"}'\n";
    fs::permissions(fake, fs::perms::owner_all);
    ai->plan->program = fake;
    ai->assistant.settings.provider = "claude-plan";
    ai->assistant.send("Tell me about this song, please, in one line");
    for (int i = 0; i < 1000 && ai->assistant.busy(); ++i) { ai->jobs.pump(); std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
    const auto& m = ai->assistant.messages();
    check(!ai->assistant.busy() && !m.empty() && m.back().text == "On it", "chat: the answer stands in the chat");
#endif
  }
  ai->disconnectClaude();
  check(!ai->claude && !fs::exists(folder + "/link.json"), "connect: disconnect closes the line");
}
// the December design's parts (Ilja, 2 Jan 2027): track tabs and cards on top, the drawer while typing, the report cards
static void newParts(Rig& r, AiServices* ai) {
  auto view = [&](const std::string& t) { return r.find(ai->assistantView, t); };
  auto press = [&](const std::string& t) {
    ui::View* v = view(t);
    if (!v) return false;
    const SkRect b = v->winRect();
    r.press({b.left() + 5, b.centerY()});
    r.settle();
    return true;
  };
  song::Song* s = ai->bridge.song();
  check(s && s->tracks.size() > 2, "parts: a song with tracks");
  if (!s || s->tracks.size() < 3) return;
  ai->assistant.clear();
  ai->tabs.clear();
  ai->bridge.showTrack(0);
  r.settle();
  const std::string a = s->tracks[0].name, b = s->tracks[1].name;
  check(view("Song " + std::to_string((int)std::lround(s->bpm)) + " BPM") != nullptr, "parts: the song's card stands on top");
  check(view("tab " + a) != nullptr, "parts: the selected track has its tab");
  ai->bridge.showTrack(1);
  r.settle();
  check(view("tab " + a) && view("tab " + b), "parts: selecting another track opens a second tab");
  check(press("tab " + a) && ai->bridge.shownTrack() == 0, "parts: pressing a tab selects that track in the song");
  check(press("close tab " + a) && !view("tab " + a) && view("tab " + b), "parts: the cross closes the tab, the selected one stays closed");
  ai->bridge.showTrack((int)s->tracks.size());
  r.settle();
  check(view("tab Master") != nullptr, "parts: the Master has a tab");

  // the drawer
  auto texts = [&](const std::string& typed) {
    std::string all;
    for (auto& p : picksFor(*ai, typed)) all += p.text + "|";
    return all;
  };
  check(texts("mas").find("Master") != std::string::npos, "drawer: commands that fit what is typed (" + texts("mas") + ")");
  check(texts("@" + a.substr(0, 2)).find(a) != std::string::npos, "drawer: @ names tracks");
  check(texts("x").empty() && texts("qqzz").empty(), "drawer: one letter or nothing that fits shows nothing");
  for (const char* what : {"widen ", "sound like "}) {
    const auto picks = picksFor(*ai, what + a);
    check(!picks.empty(), std::string("drawer: something to do with a named track: ") + what);
    for (auto& p : picks) {
      std::string by;
      if (p.group == "Track") check(!ai->skills.localAnswer(p.text, &by).empty(), "drawer: a track sentence is answered without an AI: " + p.text);
      ai->assistant.stop();
    }
  }
  ai->assistant.clear();
  ai->openAssistant("");
  r.settle();
  ui::View* field = view("Ask or type command");
  check(field != nullptr, "drawer: the field");
  if (field) {
    r.win().focus(field);
    for (const char* ch : {"m", "a", "s"}) r.win().text({ch, false});
    r.settle();
    check(view("matches while typing") != nullptr, "drawer: it fills while typing");
    r.shot("assistant-drawer");
    r.key(fn::Key::Tab);
    r.settle();
    const std::string now = static_cast<ui::TextField*>(field)->value();
    check(now.size() > 3 && !view("matches while typing") && ai->assistant.messages().empty(), "drawer: Tab puts the first match in the field, nothing is sent (" + now + ")");
    static_cast<ui::TextField*>(field)->setValue("");
  }

  // a change and its card
  const std::string t0 = s->tracks[0].name;
  auto volume = [&] { return s->tracks[0].vol; };
  ai->assistant.send("Make this track louder");
  ai->bridge.showTrack(0);
  r.settle();
  ai->assistant.clear();
  const double was = volume();
  ai->assistant.send("Make this track quieter");
  r.settle();
  const double now = volume();
  const ChatMsg* last = ai->assistant.messages().empty() ? nullptr : &ai->assistant.messages().back();
  check(last && last->card && last->card->adjustable && now < was, "card: an answer that moved a fader gets a card with an amount (" + std::string(last ? last->text : "") + ")");
  check(view("applied card") && view("A/B") && view("Next") , "card: it shows, with A/B and what to do next");
  r.shot("assistant-card");
  if (last && last->card) {
    const size_t steps = s->history().undoSteps().size();
    auto card = last->card;
    check(press("A/B") && std::fabs(volume() - was) < 1e-6, "card: A/B puts the song from before");
    check(press("A/B") && std::fabs(volume() - now) < 1e-6, "card: A/B again goes back");
    ui::View* sl = view("Slider");
    check(sl != nullptr, "card: the Amount slider");
    if (sl) {
      const SkRect bar = static_cast<ui::Slider*>(sl)->bar().makeOffset(sl->winRect().left(), sl->winRect().top());
      r.press({bar.right() - 1, bar.centerY()});
      r.settle();
      check(card->amount > 1.4 && volume() < now - 1e-4, "card: the slider goes further than what was applied (" + std::to_string(card->amount) + ")");
    }
    check(s->history().undoSteps().size() == steps, "card: slider and A/B stay inside the answer's one Undo step");
    check(ai->assistant.undoLast() && std::fabs(volume() - was) < 1e-6, "card: Undo takes the whole answer back");
    r.settle();
    check(!view("A/B"), "card: nothing to adjust once it is taken back");
  }
  ai->assistant.clear();
  ai->assistant.send("Check my mix");
  r.waitJobs(120);
  r.settle(2);
  check(view("mix check card") != nullptr, "card: the mix check has its card");
  r.shot("assistant-mix-card");
}

// --window: pictures of the Assistant window alone, for looking at its design (2 pixels per point): empty, with a chat,
// with a fix-it list, another helper, its settings, and in a small app window
static void windowPictures(const fs::path& root, const std::string& out, const std::string& songPath) {
  for (const bool small : {false, true}) {
    const int w = small ? 760 : 1280, h = small ? 520 : 820;
    Rig r((root / (small ? "window-small" : "window")).string(), out, w * 2, h * 2, 2);
    AiServices* ai = r.app->ai();
    if (!songPath.empty()) { r.app->openSong(songPath); r.settle(1); }
    r.app->frame().cmds.run("help.assistant");
    r.settle(1);
    const std::string tag = small ? "small-" : "";
    r.shot(tag + "1-empty");
    if (small) {
      ai->assistant.send("Write a techno beat");
      r.settle(3);
      r.shot(tag + "2-chat");
      continue;
    }
    ai->assistant.hold(1);
    r.settle(1);
    r.shot("5-mix-helper");
    ai->assistant.hold(1);
    ai->assistant.send("Write a techno beat");
    r.settle(3);
    r.shot("2-chat");
    ai->assistant.send("Check my mix");
    r.waitJobs(120);
    r.settle(3);
    r.shot("3-mix-check");
    ai->assistant.send("Fix-it list for my mix");
    r.waitJobs(120);
    r.settle(3);
    r.shot("4-fix-list");
    ai->assistant.clear();
    r.settle(3);
    ai->assistant.hold(1);
    ai->assistant.send("Check my mix");
    r.waitJobs(120);
    r.settle(3);
    r.shot("6-mix-helper-chat");
    ai->assistant.clear();
    ai->assistant.hold(1);
    r.settle(3);
    ai->assistant.send("Teach me");
    r.settle(3);
    r.shot("7-axolotl-chat");
    static_cast<ui::Button*>(r.find(ai->assistantView, "Commands"))->onClick();
    r.settle(1);
    r.shot("8-commands");
  }
}

int main(int argc, char** argv) {
  if (int code = 0; splitChild(argc, argv, code)) return code;
  if (int code = 0; mcpChild(argc, argv, code)) return code;
  std::setvbuf(stdout, nullptr, _IONBF, 0);  // a crash on CI still shows how far it got
  std::string out = "ai-out", songPath;
  for (int i = 1; i + 1 < argc; ++i) {
    if (!std::strcmp(argv[i], "--out")) out = argv[++i];
    else if (!std::strcmp(argv[i], "--song")) songPath = argv[++i];
  }
  fs::create_directories(out);
  const fs::path root = fs::absolute(out);
  std::atomic<bool> no{false};
  if (argc > 1 && !std::strcmp(argv[argc - 1], "--connect")) {
    connectTest((root / "connect").string(), out);
    std::printf("%d checks, %d failed\n", gChecks, gFails);
    return gFails ? 1 : 0;
  }
  if (argc > 1 && !std::strcmp(argv[argc - 1], "--window")) {
    windowPictures(root, out, songPath);
    return 0;
  }
  if (argc > 1 && !std::strcmp(argv[argc - 1], "--skills")) {  // only the assistant's skills (a few seconds)
    talkTest();
    skillsTest((root / "skills").string(), out);
    std::printf("%d checks, %d failed\n", gChecks, gFails);
    return gFails ? 1 : 0;
  }

  connectTest((root / "connect-all").string(), out);

  // ---- SHA-256 and archives
  check(sha256("abc", 3) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "SHA-256 of 'abc'");
  {
    std::string got, err;
    const std::string body(70000, 'x');
    check(extractMember(makeTgz("pkg/lib/libonnxruntime.so", body), "pkg/lib/libonnxruntime.so", got, err) && got == body, "tar.gz member extracted");
    check(!extractMember(makeTgz("a/b", "1"), "a/c", got, err), "missing member reported: " + err);
    for (auto& p : {"linux-x64", "mac-arm64", "mac-x64", "win-x64"}) {
      ModelFile f = ModelStore::onnxRuntime(p);
      check(f.sha256.size() == 64 && !f.member.empty() && f.url.find("v1.22.0") != std::string::npos, std::string("ONNX Runtime pinned for ") + p);
    }
  }

  // ---- STFT round trip, stem pipelines with stand-in models
  {
    Stft S(2048, 441, 352800);
    Audio x = noise(352800 / 44100.0, .3, 5);
    std::vector<float> re((size_t)S.F * S.T), im(re.size()), y(352800);
    S.forward(x.ch[0].data(), re.data(), im.data());
    S.inverse(re.data(), im.data(), y.data());
    double e = 0;
    for (size_t i = 0; i < y.size(); ++i) e = std::max(e, (double)std::fabs(y[i] - x.ch[0][i]));
    check(e < 1e-4, "STFT -> iSTFT gives the input back (max error " + std::to_string(e) + ")");
  }
  unmixTest(argv[0], root);
  check(stemModels().size() == 7 && stemModel("n4") && stemModel("kar") && stemModel("quick"), "seven stem choices in the drop-down");
  {
    const StemModel& m = *stemModel("n4");
    Audio in = noise(20, .3, 7);
    // stand-in HTDemucs: each stem = mix / 4 (so the stems add up to the input)
    ModelRun run = [](const std::vector<std::pair<std::string, const Tensor*>>& x, std::vector<Tensor>& o, std::string&) {
      const Tensor& t = *x[0].second;
      const int64_t N = t.shape[2];
      Tensor s;
      s.shape = {1, 4, 2, N};
      s.data.resize((size_t)8 * N);
      for (int k = 0; k < 4; ++k) for (size_t i = 0; i < (size_t)(2 * N); ++i) s.data[(size_t)k * 2 * N + i] = t.data[i] * .25f;
      o = {s};
      return true;
    };
    std::vector<Audio> st;
    std::string err;
    const auto t0 = std::chrono::steady_clock::now();
    bool ok = StemSplitter::demucs(m, run, in, {}, st, nullptr, no, err, 44100 * 4);
    check(ok && st.size() == 4, "HTDemucs chunking runs (" + std::to_string((int)ms(t0)) + " ms)");
    check(ok && maxDiff(sumOf(st, in.frames()), in, 1) < 1e-4, "HTDemucs overlap-add: the stems add up to the input");
  }
  {
    // stand-in RoFormer with comp (vocals = half the spectrum): vocals + instrumental = input
    StemModel m = *stemModel("vox");
    m.L = 44100 * 2;
    Audio in = noise(9, .3, 9);
    ModelRun run = [](const std::vector<std::pair<std::string, const Tensor*>>& x, std::vector<Tensor>& o, std::string&) {
      Tensor r = *x[0].second, i = *x[1].second;
      for (auto& v : r.data) v *= .5f;
      for (auto& v : i.data) v *= .5f;
      o = {r, i};
      return true;
    };
    std::vector<Audio> st;
    std::string err;
    bool ok = StemSplitter::roformer(m, run, in, {}, st, nullptr, no, err);
    check(ok && st.size() == 2, "RoFormer chunking runs");
    check(ok && maxDiff(sumOf(st, in.frames()), in) < 2e-3, "RoFormer: vocals + instrumental = input");
    check(ok && maxDiff(st[0], [&] { Audio h = in; for (auto& c : h.ch) for (auto& v : c) v *= .5f; return h; }(), 4096) < 2e-3,
          "RoFormer: a half mask gives half the signal");
    // karaoke packing: a mask of 1 + 0i keeps everything in the lead
    StemModel k = *stemModel("kar");
    k.L = 44100 * 2;
    ModelRun kr = [](const std::vector<std::pair<std::string, const Tensor*>>& x, std::vector<Tensor>& o, std::string&) {
      const Tensor& t = *x[0].second;
      Tensor mk;
      mk.shape = {1, 1, t.shape[2] / 2, t.shape[1], 2};
      mk.data.assign(t.data.size(), 0.f);
      for (size_t q = 0; q < mk.data.size(); q += 2) mk.data[q] = 1;
      o = {mk};
      return true;
    };
    ok = StemSplitter::roformer(k, kr, in, {}, st, nullptr, no, err);
    check(ok && maxDiff(st[0], in, 4096) < 2e-3, "karaoke mask packing (lead = input with a unit mask)");
  }
  {
    Audio in = drums(120, 16);
    Audio t = tone(220, in.seconds(), .2);
    for (int c = 0; c < 2; ++c) for (size_t i = 0; i < in.frames(); ++i) in.ch[c][i] += t.ch[c][i];
    std::vector<Audio> st;
    const auto t0 = std::chrono::steady_clock::now();
    StemSplitter::quick(in, {}, st, no);
    const double q = ms(t0);
    check(st.size() == 4 && maxDiff(sumOf(st, in.frames()), in, 2048) < 0.02, "Quick split: the four parts add up to the input (" + std::to_string((int)q) + " ms for 8 s)");
    check(peakOf(st[0]) > peakOf(st[3]) * 0.5, "Quick split: the drums land in Drums");
  }

  // ---- AI voices (stage 15b) with stand-in graphs
  {
    // encoder: the mean of the first 256 spectrogram bins over the frames; converter: frame t's first noise value for
    // its 256 samples (the noise is fixed per song frame, so this shows the chunks join in the right place)
    ModelRun enc = [](const std::vector<std::pair<std::string, const Tensor*>>& in, std::vector<Tensor>& o, std::string&) {
      const Tensor& s = *in[0].second;
      Tensor t;
      t.shape = {1, 256};
      t.data.assign(256, 0.f);
      const int64_t n = s.shape[1];
      for (int64_t j = 0; j < n; ++j) for (int k = 0; k < 256; ++k) t.data[k] += s.data[j * VoiceAi::NB + k] / n;
      o = {t};
      return true;
    };
    int convCalls = 0;
    ModelRun conv = [&convCalls](const std::vector<std::pair<std::string, const Tensor*>>& in, std::vector<Tensor>& o, std::string& e) {
      ++convCalls;
      const Tensor* nz = nullptr;
      for (auto& [k, v] : in) if (k == "noise") nz = v;
      if (!nz || in.size() != 4) { e = "inputs"; return false; }
      const int64_t T = nz->shape[2];
      Tensor t;
      t.shape = {1, 1, T * 256};
      t.data.resize((size_t)T * 256);
      for (int64_t f = 0; f < T; ++f) for (int k = 0; k < 256; ++k) t.data[f * 256 + k] = nz->data[f];
      o = {t};
      return true;
    };
    int T = 0;
    std::vector<float> x(kVoiceSr, 0.f);
    (void)VoiceAi::spectrogram(x, T);
    check(T == 86, "voice spectrogram frames for 1 s (" + std::to_string(T) + ")");
    check(VoiceAi::noise(40, 3)[1] == VoiceAi::noise(39, 4)[2], "voice noise is fixed per song frame");
    VoiceAi va(*new ModelStore((root / "vstore").string(), nullptr), "linux-x64", (root / "vstate").string());
    auto vs = va.voices();
    check(vs.size() == 3 && vs[0].builtin && vs[0].se.size() == 256 && std::fabs(vs[0].se[0]) < 1, "three built-in voices with 256-number colours");
    check(!va.installed() && va.downloadMb() > 60, "voice model not here yet (" + f1s(va.downloadMb()) + " MB to download)");
    va.encRun = enc;
    va.convRun = conv;
    std::string err;
    Voice v;
    Audio ex = tone(180, 4, .4, 48000, 360);
    check(va.makeVoice("Ex", "test", ex, v, err) && !v.id.empty() && v.se.size() == 256, "voice made from a 4 s example " + err);
    Voice v2;
    check(!va.makeVoice("Short", "", tone(180, 1, .4), v2, err), "a 1 s example is refused: " + err);
    vs = va.voices();
    check(vs.size() == 4 && vs[3].id == v.id && std::fabs(vs[3].se[5] - v.se[5]) < 1e-5, "the made voice is saved and read back");
    Audio rec = tone(220, 9.3, .4, 44100), outA;
    convCalls = 0;
    check(va.sing(rec, vs[0], outA, nullptr, no, err) && outA.sr == 44100 && outA.frames() == rec.frames(), "sing: same rate and length as the recording " + err);
    check(convCalls == 3, "sing: 9.3 s converted in three 4 s chunks (" + std::to_string(convCalls) + ")");
    {
      std::vector<float> x22 = mono(resample(rec, kVoiceSr)), y;
      check(VoiceAi::convert(conv, x22, v.se, v.se, y, nullptr, no, err), "convert runs");
      int Tn = 0;
      (void)VoiceAi::spectrogram(x22, Tn);
      std::vector<float> nz = VoiceAi::noise(0, Tn);
      double worst = 0;
      for (size_t j = 0; j < std::min(y.size(), (size_t)Tn * 256); ++j) worst = std::max(worst, (double)std::fabs(y[j] - nz[j / 256]));
      check(worst < 1e-6, "convert: the chunks join without a seam");
    }
    check(va.removeVoice(v.id) && va.voices().size() == 3, "a made voice can be forgotten");
  }

  // ---- sample listening
  {
    fs::path sd = root / "samples";
    fs::create_directories(sd);
    std::string err;
    writeWav((sd / "pad A 1.wav").string(), tone(440, 2, .4, 44100, 660), err);
    writeWav((sd / "pad A 2.wav").string(), tone(440, 2.2, .35, 44100, 660), err);
    writeWav((sd / "noise hit.wav").string(), noise(.6, .5, 1), err);
    writeWav((sd / "drum loop 120bpm.wav").string(), drums(120, 8), err);
    writeWav((sd / "bass C.wav").string(), tone(65.4, 1.2, .6), err);
    SampleLibrary lib;
    lib.addFolder(sd.string());
    check(lib.samples().size() == 5 && lib.todo() == 5, "library finds the 5 WAV files");
    const auto t0 = std::chrono::steady_clock::now();
    lib.runIdle(100, no);
    check(lib.todo() == 0, "every sample listened to (" + std::to_string((int)ms(t0)) + " ms)");
    const Sample* pad1 = nullptr;
    const Sample* loop = nullptr;
    for (auto& s : lib.samples()) { if (s.name == "pad A 1") pad1 = &s; if (s.name == "drum loop 120bpm") loop = &s; }
    check(pad1 && pad1->a.fp.size() == 34 && !pad1->a.peaks.empty(), "fingerprint (34 numbers) and mini waveform");
    check(loop && loop->a.kind == "loop" && std::fabs(loop->a.bpm - 120) < .5, "the loop's tempo from its name");
    if (pad1) {
      auto sim = lib.similar(pad1->a, 10, pad1->path);
      check(!sim.empty() && sim[0].first->name == "pad A 2", "Find similar: the other pad comes first (" + (sim.empty() ? "" : sim[0].first->name) + ")");
    }
    SongKey sk = songKeyFromNotes({{57, 1}, {60, 1}, {64, 1}, {57, 1}, {59, 1}, {60, 2}, {62, 1}, {64, 2}, {65, 1}, {67, 1}, {69, 2}}, 120);
    check(sk.root >= 0, "song key from its notes: " + keyName(sk.root, sk.mode));
    if (loop) { Fit f = SampleLibrary::fits(loop->a, sk); check(f.tempo == 1, "Fits this song: the 120 BPM loop matches (" + f.why + ")"); }
    SampleLibrary back;
    back.load(lib.save());
    check(back.samples().size() == 5 && back.todo() == 0, "listening results saved and read back");
  }


  // ---- Generate
  {
    auto e = euclid(16, 4);
    check(e[0] && e[4] && e[8] && e[12] && std::count(e.begin(), e.end(), true) == 4, "Euclid 4 in 16 = four on the floor");
    check(genres().size() == 20 && genre("Psytrance") && genre("Dubstep"), "20 genres");
    auto kit = genKit(*genre("Techno"), 4);
    check(kit.size() > 60, "full kit, 4 bars of Techno (" + std::to_string(kit.size()) + " notes)");
    MusicKey k{9, true};
    auto prog = progression(*genre("House"), k, 4);
    check(chordName(prog[0]) == "Am7", "House in A minor starts on Am7 (" + chordName(prog[0]) + ")");
    auto ch = genChords(prog);
    int jump = 0;
    for (size_t i = 3; i < ch.size(); ++i) jump = std::max(jump, std::abs(ch[i].p - ch[i - 3].p));
    check(jump <= 12, "chords voice-led (largest move " + std::to_string(jump) + " semitones)");
    MelOpts mo;
    mo.key = k;
    mo.chords = prog;
    auto mel = genMelody(mo);
    const auto pcs = k.pcs();
    bool inScale = !mel.empty();
    for (auto& n : mel) inScale &= std::find(pcs.begin(), pcs.end(), n.p % 12) != pcs.end();
    check(inScale, "melody stays in A minor (" + std::to_string(mel.size()) + " notes)");
    check(chordTones({7, "dom7"}) == std::vector<int>({0, 4, 7, 10}) && chordTones({7, "7"}) == chordTones({7, "dom7"}) && chordTones({2, "m7b5"}) == std::vector<int>({0, 3, 6, 10}),
          "a melody over a chord of the chord lane knows its notes, whatever its kind");
    std::vector<GNote> cmaj;
    for (int p : {60, 62, 64, 65, 67, 69, 71, 72, 64, 67, 60, 60}) cmaj.push_back({(double)cmaj.size(), 1, p, .8});
    MusicKey mk = matchKey(cmaj);
    check(mk.root == 0 && !mk.minor, "Match: C major scale -> " + mk.name());
    auto rev = transform(mel, "reverse", 0, k);
    check(rev.size() == mel.size(), "transform reverse keeps the notes");
    std::string err;
    check(writeMidiFile((root / "kit.mid").string(), kit, 128, err) && fs::file_size(root / "kit.mid") > 100, "MIDI file written");
    std::ifstream mf(root / "kit.mid", std::ios::binary);
    char hd[4];
    mf.read(hd, 4);
    check(!std::memcmp(hd, "MThd", 4), "MIDI file header");
  }

  songReadTests();
  if (std::getenv("FN_READ_SONG")) return gFails ? 1 : 0;
  generateTests(root, out);

  // ---- Sing to notes
  {
    Audio a;
    a.sr = 44100;
    a.ch.assign(1, {});
    for (int p : {60, 64, 67}) {
      const double hz = 440 * std::pow(2, (p - 69) / 12.0);
      for (size_t i = 0; i < 44100 / 2; ++i) a.ch[0].push_back((float)(.4 * std::sin(2 * kPi * hz * i / 44100) + .1 * std::sin(4 * kPi * hz * i / 44100)));
      for (size_t i = 0; i < 4410; ++i) a.ch[0].push_back(0);
    }
    auto n = singToNotes(a, 120);
    std::string ps;
    for (auto& x : n) ps += std::to_string(x.p) + " ";
    check(n.size() >= 3 && n[0].p == 60 && n[n.size() - 1].p == 67, "Sing to notes: C E G heard (" + ps + ")");
  }

  // ---- assistant with a fake AI
  {  // a job being picked up counts as busy: otherwise the pump stops and its result never arrives (a stuck Split, 22 Dec)
    Jobs jobs(2);
    int missed = 0;
    for (int i = 0; i < 40000; ++i) {
      bool done = false;
      jobs.run([&done](Jobs::Cancel) -> std::function<void()> { return [&done] { done = true; }; });
      while (!done) {
        const bool idle = !jobs.busy();
        jobs.pump();
        if (idle && !done) { ++missed; jobs.wait(); }
      }
    }
    check(missed == 0, "jobs: never idle while a result is still to come (" + std::to_string(missed) + " of 40000)");
  }
  {
    Jobs jobs(1);
    Skills sk;
    FakeHttp http;
    MemoryKeyStore keys;
    Assistant as(&http, &keys, jobs, sk);
    int ran = 0;
    Skill s;
    s.id = "t";
    s.tools.push_back({"get_song", "song", Json::object(), [&](const Json&) { ++ran; return std::string("{\"bpm\":128}"); }});
    s.chips = {"Check my mix"};
    s.local = [](const std::string& t) { return t == "Check my mix" ? std::string("local answer") : std::string(); };
    sk.add(s);
    check(!as.hasKey(), "no key at first");
    as.send("Check my mix");
    check(as.messages().size() == 2 && as.messages()[1].text == "local answer", "a skill answers locally without the AI");
    check(!as.setKey("nonsense"), "a wrong key shape is refused");
    check(as.setKey("sk-ant-api03-" + std::string(40, 'a')) && as.hasKey(), "key saved in the key store");
    http.answers = {
        R"({"content":[{"type":"tool_use","id":"tu1","name":"get_song","input":{}}],"stop_reason":"tool_use","usage":{"input_tokens":1000,"output_tokens":50}})",
        R"({"content":[{"type":"text","text":"It runs at 128 BPM."}],"stop_reason":"end_turn","usage":{"input_tokens":1200,"output_tokens":20}})"};
    as.send("How fast is it?");
    for (int i = 0; i < 500 && as.busy(); ++i) { jobs.pump(); std::this_thread::sleep_for(std::chrono::milliseconds(2)); }
    jobs.wait();
    check(ran == 1, "the AI's tool call ran on our side");
    check(!as.messages().empty() && as.messages().back().text == "It runs at 128 BPM.", "the AI's answer after the tool");
    check(http.seen.size() == 2 && http.seen[0].url == "https://api.anthropic.com/v1/messages", "two Claude API requests");
    bool keyHdr = false;
    for (auto& h : http.seen[0].headers) keyHdr |= h.first == "x-api-key" && h.second.rfind("sk-ant-", 0) == 0;
    check(keyHdr, "the key goes only in the header");
    Json body2 = Json::parse(http.seen[1].body);
    check(body2.find("messages") && body2.find("messages")->a.size() == 3 && body2.find("tools"), "second request carries the tool result");
    check(as.monthUsd() > 0, "spend counted (" + std::to_string(as.monthUsd()) + " $)");
    // OpenAI-compatible (Ollama: no key)
    as.clear();
    as.settings.provider = "ollama";
    http.seen.clear();
    http.answers = {
        R"({"choices":[{"message":{"content":"","tool_calls":[{"id":"c1","type":"function","function":{"name":"get_song","arguments":"{}"}}]}}],"usage":{"prompt_tokens":10,"completion_tokens":5}})",
        R"({"choices":[{"message":{"content":"128 BPM."}}]})"};
    as.send("Tempo?");
    jobs.wait();
    for (int i = 0; i < 500 && as.busy(); ++i) { jobs.pump(); std::this_thread::sleep_for(std::chrono::milliseconds(2)); }
    check(ran == 2 && !as.messages().empty() && as.messages().back().text == "128 BPM.", "OpenAI-compatible provider with function calls");
    check(!http.seen.empty() && http.seen[0].url == "http://127.0.0.1:11434/v1/chat/completions", "Ollama address");
    Json b2 = http.seen.size() > 1 ? Json::parse(http.seen[1].body) : Json();
    bool toolMsg = false;
    if (auto* m = b2.find("messages")) for (auto& x : m->a) toolMsg |= x.get("role") == "tool" && x.get("tool_call_id") == "c1";
    check(toolMsg, "tool result sent back as a 'tool' message");
    check(redact("key sk-ant-api03-abcdefghijklmnop here").find("abcdefgh") == std::string::npos, "keys are redacted from errors");
  }

  {  // the team: the question picks who answers, a press holds one, the AI is told only when it changes
    Jobs jobs(1);
    Skills sk;
    FakeHttp http;
    MemoryKeyStore keys;
    Assistant as(&http, &keys, jobs, sk);
    check(helperFor("Check my mix", 0) == 1 && helperFor("Is it loud enough? LUFS?", 0) == 2 && helperFor("Make a longer breakdown", 0) == 3 &&
              helperFor("Write a techno beat", 0) == 4 && helperFor("A darker synth preset", 0) == 5,
          "team: each job's question finds its animal");
    check(helperFor("yes, do it", 3) == 3 && helperFor("What is the frequency?", 0) == 0, "team: a follow-up stays, a word inside a word does not count");
    check(helperFor("check the live latency", 0) == 6, "team: Anubis takes the stage question");
    {  // all thirty, by Ilja's picks of 2 Jan 2027
      std::set<std::string> names, jobs;
      std::set<int> animals;
      for (const Helper& h : team()) {
        names.insert(h.name); jobs.insert(h.job); animals.insert((int)h.animal);
        check(h.group >= 0 && h.group < (int)std::size(kGroups) && *h.fact && *h.does && (!h.soon), std::string("team: complete, ") + h.name);
      }
      check(team().size() == 30 && names.size() == 30 && jobs.size() == 30 && animals.size() == 30, "team: thirty, no name, job or animal twice");
      auto whoFor = [](const char* q) { return std::string(team()[(size_t)helperFor(q, 0)].name); };
      const std::pair<const char*, const char*> asks[] = {
          {"Check the kick and bass phase", "Cetus"}, {"Compress the drum bus harder", "Clamp"}, {"Match my mix to a reference", "Chroma"},
          {"Is anything clipping?", "Cobra"}, {"Detect the key of this loop", "Fennec"}, {"Remove the clicks and hum", "Ursa"},
          {"Make a drum fill", "Picus"}, {"More swing on the shuffle", "Frog"}, {"Turn this into a loop", "Cycle"}, {"Start a new template", "Hippo"},
          {"Chop this sample", "Lyra"}, {"Tune my vocal", "Arion"}, {"Morph one into the other", "Morpho"}, {"Arm a take with a count in", "Chelys"},
          {"Add a crossfade", "Horus"}, {"Warp it to the grid", "Gallus"}, {"Route it to a bus with a send", "Weaver"},
          {"Restore the earlier history", "Raven"}, {"Rename the stems", "Hive"}, {"What is the shortcut?", "Lepus"},
          {"Map this knob to my controller", "Pegasus"}, {"Put video on the projector", "Peacock"}, {"Teach me sidechaining basics, explain how", "Mentor"},
          {"That was subtle, humanize nothing", "Frog"}};
      for (auto& [q, want] : asks) check(whoFor(q) == want, std::string("team: ") + q + " -> " + want + ", got " + whoFor(q));
    }
    int moves = 0;
    as.moved = [&] { ++moves; };
    as.setKey("sk-ant-api03-" + std::string(40, 'a'));
    const std::string said = R"({"content":[{"type":"text","text":"ok"}],"stop_reason":"end_turn","usage":{"input_tokens":1,"output_tokens":1}})";
    http.answers = {said, said, said};
    auto ask = [&](const char* q) {
      as.send(q);
      for (int i = 0; i < 500 && as.busy(); ++i) { jobs.pump(); std::this_thread::sleep_for(std::chrono::milliseconds(2)); }
    };
    ask("The kick and bass clash");
    check(as.helper() == 1 && moves == 2, "team: Vesper takes the mix question, thinking begins and ends");
    ask("still too much mud");
    as.hold(4);
    ask("The kick and bass clash");
    check(as.helper() == 4 && as.held() == 4, "team: the held one answers whatever is asked");
    auto told = [&](size_t i, const char* name) { return i < http.seen.size() && std::string(http.seen[i].body).find(std::string("Answer as ") + name) != std::string::npos; };
    auto count = [](const std::string& s, const std::string& w) { int n = 0; for (size_t at = s.find(w); at != std::string::npos; at = s.find(w, at + 1)) ++n; return n; };
    check(told(0, "Vesper") && told(2, "Ibis") && http.seen.size() == 3 && count(http.seen[1].body, "Answer as ") == 1, "team: the AI is told who answers when that changes");
    as.hold(4);
    check(as.held() == 0 && as.helper() == 0, "team: a second press lets go");
    as.hold((int)team().size());
    check(as.held() == 0, "team: a place that is not there cannot be held");
  }

  // ---- the app's screens
  {
    Rig r((root / "state").string(), out);
    AiServices* ai = r.app->ai();
    check(ai != nullptr, "AppCore made the AI services");
    for (const char* id : {"help.assistant", "note.generate", "note.sing", "audio.splitStems", "smp.panel", "inst.cortex.models", 
                           "audio.voiceAi", "fx.snps.add", "inst.cortex.add"})
      check(r.app->frame().cmds.find(id) != nullptr, std::string("command ") + id);
    if (!songPath.empty()) {
      check(r.app->openSong(songPath), "song opened for the screens");
      r.settle(1);
    }
    // assistant: greeting, a local answer, a key-less answer
    r.app->frame().cmds.run("help.assistant");
    r.settle();
    check(ai->assistantView && r.find(ai->assistantView, "Hi, I'm Axolotl."), "assistant opens with the greeting");
    r.shot("assistant-welcome");
    // the axolotl behind the chat (Ilja, 2 Jan 2027) and the row of the team (Ilja's picks, 31 Dec 2026)
    ui::View* pic = r.find(ai->assistantView, "axolotl behind the chat");
    check(pic != nullptr && !r.find(ai->assistantView, "animal behind the chat"), "assistant: the axolotl is behind the chat, and no other animal with it");
    if (!pic) return 1;
    {  // Ilja, 2 Jan 2027: two gears, an undo that said nothing, Clear in the middle of the row
      check(!r.find(ai->assistantView, "⚙") && !r.find(ai->assistantView, "↶"), "assistant: no gear of its own beside the window's, no bare undo arrow");
      check(!r.find(ai->assistantView, "Clear") && !r.find(ai->assistantView, "Undo last change"), "assistant: an empty chat shows no Clear and no Undo");
      check(r.find(ai->assistantView, "Commands") && r.find(ai->assistantView, "Send"), "assistant: Commands and Send stand beside the field");
    }
    for (const char* job : {"Ask", "Mix", "Master", "Arrange", "Write", "Sound"})
      check(r.find(ai->assistantView, std::string("helper ") + job) != nullptr, std::string("assistant: the team has ") + job);
    check(r.find(ai->assistantView, "all helpers") && !r.find(ai->assistantView, "helper Controls"), "assistant: the row holds six, All holds every one");
    const SkRect chat = ai->assistantView->winRect();
    auto spot = [&] {  // where it shows: the area its overlay may draw in, window points
      return pic->overlayArea().makeOffset(chat.left(), chat.top());
    };
    auto pixels = [&](const SkRect& in) {
      SkBitmap b;
      b.allocN32Pixels((int)in.width(), (int)in.height());
      r.surf->readPixels(b, (int)in.left(), (int)in.top());
      std::vector<SkColor> v;
      for (int y = 0; y < b.height(); ++y) for (int x = 0; x < b.width(); ++x) v.push_back(b.getColor(x, y));
      return v;
    };
    const SkRect home = spot();
    r.settle(rest::Sealer::quietSec + 2);  // the Sound seal looks once, some seconds after the last change
    {
      ui::View* hi = r.find(ai->assistantView, "Hi, I'm Axolotl.");
      check(hi && home.height() > 150 && home.top() >= hi->winRect().bottom(), "assistant: it stands under the greeting");
      const auto before = pixels(home);
      r.settle(1);
      check(pixels(home) == before && !r.app->needsFrame(r.now + 5), "assistant: at rest it stands still and asks for no frame");
    }
    auto clipCount = [&] {
      size_t n = 0;
      if (song::Song* s = ai->bridge.song ? ai->bridge.song() : nullptr) for (auto& t : s->tracks) n += t.clips.size();
      return n;
    };
    const size_t clipsBefore = clipCount();
    ai->assistant.send("Write a techno beat");
    r.settle();
    if (!songPath.empty()) {
      check(clipCount() == clipsBefore + 1, "the beat is written into a new clip of the song (" + ai->assistant.messages()[1].text + ")");
      {  // the Undo stands under the answer and says what it takes back
        auto* undo = static_cast<ui::Button*>(r.find(ai->assistantView, "Undo: Write a techno beat"));
        check(undo && r.find(ai->assistantView, "Clear"), "assistant: the answer that changed the song has its Undo, named after the question; Clear is there now");
        if (undo) undo->onClick();
        r.settle();
        check(clipCount() == clipsBefore, "assistant: that Undo takes the written clip back");
        check(!r.find(ai->assistantView, "Undo: Write a techno beat"), "assistant: nothing left to take back, so no Undo is shown");
        ai->assistant.send("Write a techno beat");
        r.settle();
      }
      check(ai->bridge.undo && ai->bridge.undo() && clipCount() == clipsBefore, "undo takes the written clip back");
      ai->assistant.send("Write a techno beat");
      r.settle();
      ai->assistant.clear();
      ai->assistant.send("Write a techno beat");
      r.settle();
    }
    check(!ai->generated.empty() && ai->assistant.messages().size() == 2, "assistant writes a beat locally (" + std::to_string(ai->generated.size()) + " notes)");
    ai->assistant.send("Check my mix");
    r.waitJobs(120);
    check(ai->assistant.messages().size() == 4, "assistant: Check my mix answers");
    std::printf("mix answer: %s\n", ai->assistant.messages()[3].text.c_str());
    r.settle(2);
    r.shot("assistant-chat");
    {  // the question was the mixing helper's: its picture stands where the axolotl stood, out of the way now
      ui::View* bat = r.find(ai->assistantView, "animal behind the chat");
      check(bat && !r.find(ai->assistantView, "axolotl behind the chat") && ai->assistant.helper() == 1, "assistant: Check my mix is answered by the mixing helper, with its own picture");
      if (!bat) return 1;
      const SkRect at = bat->overlayArea().makeOffset(chat.left(), chat.top());
      check(at.top() > home.top() + 60 && at.height() > 40 && at.height() < home.height(), "assistant: once the chat talks the animal is out of the way, its head looks out from behind the buttons");
      if (ui::View* b = r.find(ai->assistantView, "Commands")) {  // a button in front of it hides it
        const SkRect on = b->winRect().makeInset(3, 3);
        const auto with = pixels(on);
        bat->alpha = 0;
        r.app->draw(r.surf->getCanvas(), r.W, r.H, 1, r.now, true);
        const bool same = pixels(on) == with;
        bat->alpha = 1;
        check(same, "assistant: it never shows over a button");
      }
    }
    {
      ai->assistant.clear();
      r.frame();
      for (int i = 0; i < 20; ++i) r.frame();
      const float mid = spot().top();
      check(r.find(ai->assistantView, "axolotl behind the chat") && ai->assistant.helper() == 0, "assistant: Clear, and the axolotl is back");
      check(mid > home.top() + 2 && mid < chat.bottom() - 60, "assistant: it glides back, not in one jump");
      r.settle(2);
      check(std::fabs(spot().top() - home.top()) < 2, "assistant: after Clear it stands where it was (" + std::to_string(spot().top()) + " / " + std::to_string(home.top()) + ")");
      r.shot("assistant-cleared");
    }
    {  // another helper: its own drawing takes the axolotl's place, and the buttons under the chat are its own
      ai->assistant.hold(1);
      r.settle();
      ui::View* bat = r.find(ai->assistantView, "animal behind the chat");
      check(bat && !r.find(ai->assistantView, "axolotl behind the chat") && r.find(ai->assistantView, "Hi, I'm Vesper.") && r.find(ai->assistantView, "Bat"), "assistant: a press on Mix, and Vesper greets, with the animal it is beside the name, with its own picture");
      check(bat && bat->overlayArea().height() < 140, "assistant: another helper's picture is small, it does not fill the window");
      check(!r.find(ai->assistantView, "Teach me") && r.find(ai->assistantView, "Fix-it list for my mix"), "assistant: the buttons under the chat are the helper's own");
      r.shot("assistant-mix-helper");
      ai->assistant.hold(1);
      r.settle();
      check(r.find(ai->assistantView, "axolotl behind the chat") && r.find(ai->assistantView, "Teach me"), "assistant: a press again, and the axolotl is back");
    }
    {  // all thirty: the grid takes the chat's place, a press holds one and brings it into the row
      auto press = [&](const char* what) {
        ui::View* v = r.find(ai->assistantView, what);
        check(v != nullptr, std::string("assistant: ") + what);
        if (!v) return;
        const SkRect b = v->winRect();
        r.press({b.centerX(), b.centerY()});
        r.settle();
      };
      press("all helpers");
      check(r.find(ai->assistantView, "helper Controls") && r.find(ai->assistantView, "helper Low end"), "assistant: All shows every helper");
      r.shot("assistant-all");
      press("helper Low end");
      check(ai->assistant.helper() == ai->assistant.held() && std::string(team()[(size_t)ai->assistant.held()].name) == "Cetus", "assistant: a press holds Cetus");
      check(!r.find(ai->assistantView, "helper Controls") && r.find(ai->assistantView, "helper Low end") && r.find(ai->assistantView, "Hi, I'm Cetus."), "assistant: Cetus has a place in the row and greets");
      r.shot("assistant-cetus");
      ai->assistant.hold(ai->assistant.held());
      r.settle();
    }
    if (!songPath.empty()) newParts(r, ai);
    r.closeAll();
    // Generate
    r.app->frame().cmds.run("note.generate");
    r.settle();
    check(!ai->generated.empty(), "Generate shows a full kit");
    r.shot("generate");
    {  // Genre, Phonk with real presses: the window stays and the app lives (crash of 22 Dec: the menu's entry ran in a freed window)
      ui::Window& w = r.win();
      ui::View* g = w.topLayer();
      auto part = [&](ui::View* v, const std::string& t) -> ui::View* {
        std::function<ui::View*(ui::View*)> go = [&](ui::View* x) -> ui::View* {
          if (x->hidden()) return nullptr;
          if (x->describe().rfind(t, 0) == 0) return x;
          for (auto& k : x->children()) if (ui::View* f = go(k.get())) return f;
          return nullptr;
        };
        return go(v);
      };
      auto click = [&](ui::View* v) {
        if (!v) return;
        const SkRect b = v->winRect();
        PointerEvent e{};
        e.x = b.centerX() * w.theme().zoom; e.y = b.centerY() * w.theme().zoom; e.clicks = 1;
        for (auto k : {PointerEvent::Move, PointerEvent::Down, PointerEvent::Up}) { e.kind = k; w.pointer(e); r.settle(0.1); }
      };
      auto open = [&](const std::string& button) { click(part(g, button)); r.settle(); return w.hasLayer(g) && w.topLayer() != g ? w.topLayer() : nullptr; };
      ui::View* m = open("Style: House");
      check(m && part(g, "Style: House"), "Generate stays open while the Genre menu is open");
      r.shot("generate-genre-menu");
      click(m ? part(m, "Phonk") : nullptr);
      check(m && w.topLayer() == g && part(g, "Style: Phonk"), "picking Phonk closes only the menu, and Generate shows Phonk");
      r.shot("generate-phonk");
      m = open("Style: Phonk");
      click(part(g, "Busy and loose"));  // beside the menu
      check(m && w.topLayer() == g, "a press in the window closes its open menu");
      const std::string key = ai->generated.empty() ? "" : "D major";
      m = open("Make: Drums");
      click(m ? part(m, "Melody") : nullptr);
      m = nullptr;
      for (const char* n : {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"})
        for (const char* q : {" minor", " major"}) if (!m && part(g, "Key: " + std::string(n) + q)) m = open("Key: " + std::string(n) + q);
      click(m ? part(m, key) : nullptr);
      check(m && w.topLayer() == g && part(g, "Key: " + key), "the key menu works the same way");
      m = open("Style: Phonk");
      w.closeLayer(g);
      check(m && !w.hasLayer(m), "closing the window closes its open menu");
      r.settle();
    }
    r.closeAll();
    // Split (Quick, on a made-up song) — no download needed
    std::string err;
    Audio mixA = drums(124, 16);
    Audio t = tone(330, mixA.seconds(), .2);
    for (int c = 0; c < 2; ++c) for (size_t i = 0; i < mixA.frames(); ++i) mixA.ch[c][i] += t.ch[c][i];
    writeWav((root / "song.wav").string(), mixA, err);
    const size_t tracksAtSplit = !songPath.empty() && ai->bridge.song() ? ai->bridge.song()->tracks.size() : 0;
    ui::View* sp = ai->openSplit((root / "song.wav").string());
    r.settle();
    r.shot("split");
    {  // Unmix: a drag moves Sax & Brass to the top, row by row, and only Other needs no model
      std::function<ui::View*(ui::View*, const std::function<bool(ui::View*)>&)> first = [&](ui::View* v, const std::function<bool(ui::View*)>& is) -> ui::View* {
        if (v->hidden()) return nullptr;
        if (is(v)) return v;
        for (auto& k : v->children()) if (auto* f = first(k.get(), is)) return f;
        return nullptr;
      };
      auto starts = [](std::string s) { return [s](ui::View* v) { return v->describe().rfind(s, 0) == 0; }; };
      auto click = [&](float x, float y) { r.app->pointer({PointerEvent::Down, x, y, 0, 1, 0}); r.app->pointer({PointerEvent::Up, x, y, 0, 1, 0}); };
      ui::View* list = first(sp, starts("unmix parts"));
      ui::View* usual = first(sp, starts("Usual order"));
      check(list && !usual && list->describe() == "unmix parts: Vocals, Drums, Bass, Guitar, Piano, Sax & Brass, Other,", "Unmix opens with its seven parts, the horns after the band");
      const SkRect l = list->winRect();
      auto drag = [&](int from, int to, bool drop) {
        const float x = l.left() + 100, a = l.top() + 25.f * from + 12, b = l.top() + 25.f * to + 12;
        r.app->pointer({PointerEvent::Down, x, a, 0, 1, 0});
        for (int k = 1; k <= 6; ++k) { r.app->pointer({PointerEvent::Move, x, a + (b - a) * k / 6, 0, 1, 0}); r.frame(); }
        if (!drop) { r.settle(); r.shot("split-drag"); }
        r.app->pointer({PointerEvent::Up, x, b, 0, 1, 0});
      };
      drag(6, 0, true);
      check(list->describe() == "unmix parts: Vocals, Drums, Bass, Guitar, Piano, Sax & Brass, Other,", "Other cannot be dragged, and a drag ticks nothing off");
      drag(0, 6, true);
      check(list->describe() == "unmix parts: Drums, Bass, Guitar, Piano, Sax & Brass, Vocals, Other,", "nothing goes under Other: " + list->describe());
      r.settle(1);
      usual = first(sp, starts("Usual order"));
      check(usual != nullptr && first(sp, starts("Own order: 3 passes")) != nullptr, "an own order says how many passes it takes");
      if (usual) static_cast<ui::Button*>(usual)->onClick();
      check(list->describe() == "unmix parts: Vocals, Drums, Bass, Guitar, Piano, Sax & Brass, Other," && !first(sp, starts("Usual order")), "Usual order puts them back");
      r.settle(1);
      drag(5, 0, false);
      check(list->describe() == "unmix parts: Sax & Brass, Vocals, Drums, Bass, Guitar, Piano, Other,", "dragged to the top, Sax & Brass come first: " + list->describe());
      const double was = r.now;
      while (r.now < was + .1) r.frame();
      check(r.app->needsFrame(r.now + 1 / 60.0), "the rows are on their way");
      auto now = [&](const std::string& name) {
        r.app->draw(r.surf->getCanvas(), r.W, r.H, 1, r.now, true);
        SkPixmap pm;
        r.surf->peekPixels(&pm);
        SkFILEWStream f((r.out + "/" + name + ".png").c_str());
        SkPngEncoder::Encode(&f, pm, {});
      };
      now("split-moving");
      r.settle(1);
      check(!r.app->needsFrame(r.now + 1 / 60.0), "and come to rest");
      r.shot("split-horns-first");
      for (int i = 0; i < 6; ++i) click(l.left() + 100, l.top() + 25 * i + 12);
      check(list->describe() == "unmix parts: Other,", "a click takes a part off the list: " + list->describe());
      ui::View* go = first(sp, [](ui::View* v) { return v->describe() == "Split"; });
      static_cast<ui::Button*>(go)->onClick();
      for (int i = 0; i < 300 && ai->lastSplitInfo.empty(); ++i) r.waitJobs(.2);
      check(ai->lastSplitInfo.rfind("1 stem in", 0) == 0 && list->parent()->hidden() && go->describe() == "Split again", "while listening the choices are folded away (" + ai->lastSplitInfo + ")");
      r.shot("split-folded");
      static_cast<ui::Button*>(go)->onClick();
      r.settle();
      check(!list->parent()->hidden() && go->describe() == "Split", "Split again brings them back");
      ai->lastSplitInfo.clear();
      {  // the parts that start unticked: shown by More, the kit goes where Drums goes
        ui::View* more = first(sp, starts("More: kick"));
        if (auto* u = first(sp, starts("Usual order"))) static_cast<ui::Button*>(u)->onClick();
        r.settle(1);
        const SkRect a = list->winRect();
        for (int i = 0; i < 6; ++i) click(a.left() + 100, a.top() + 25 * i + 12);
        const float h7 = list->bounds().height();
        if (more) static_cast<ui::Button*>(more)->onClick();
        r.settle(1);
        check(more && more->hidden() && list->bounds().height() == h7 + 5 * 25 && list->describe() == "unmix parts: Vocals, Drums, Bass, Guitar, Piano, Sax & Brass, Other,", "More shows five more parts, unticked");
        const SkRect b = list->winRect();
        click(b.left() + 120, b.top() + 25 * 2 + 12);
        check(list->describe() == "unmix parts: Vocals, Drums, Kick, Bass, Guitar, Piano, Sax & Brass, Other,", "Kick is ticked: " + list->describe());
        r.shot("split-more");
        auto drag2 = [&](int from, int to) {
          const float x = b.left() + 120, at = b.top() + 25.f * from + 12, end = b.top() + 25.f * to + 12;
          r.app->pointer({PointerEvent::Down, x, at, 0, 1, 0});
          for (int k = 1; k <= 6; ++k) { r.app->pointer({PointerEvent::Move, x, at + (end - at) * k / 6, 0, 1, 0}); r.frame(); }
          r.app->pointer({PointerEvent::Up, x, end, 0, 1, 0});
        };
        drag2(2, 0);
        check(list->describe() == "unmix parts: Vocals, Drums, Kick, Bass, Guitar, Piano, Sax & Brass, Other,", "the kit stays under Drums");
        r.settle(1);
        drag2(1, 0);
        check(list->describe() == "unmix parts: Drums, Kick, Vocals, Bass, Guitar, Piano, Sax & Brass, Other,", "Drums take their kit along: " + list->describe());
        r.settle(1);
        if (auto* u = first(sp, starts("Usual order"))) static_cast<ui::Button*>(u)->onClick();
        r.settle(1);
        click(b.left() + 120, b.top() + 25 * 2 + 12);
        check(list->describe() == "unmix parts: Vocals, Drums, Bass, Guitar, Piano, Sax & Brass, Other,", "Kick is off again");
      }
    }
    // pick Quick and run it through the screen's own button path
    {
      std::function<ui::View*(ui::View*, const std::string&)> byText = [&](ui::View* v, const std::string& s) -> ui::View* {
        if (v->describe() == s) return v;
        for (auto& k : v->children()) if (auto* f = byText(k.get(), s)) return f;
        return nullptr;
      };
      auto* quick = static_cast<ui::Button*>(byText(sp, "Quick (sketch)"));
      auto* go = static_cast<ui::Button*>(byText(sp, "Split"));
      std::printf("split: quick %p go %p\n", (void*)quick, (void*)go);
      if (quick && quick->onClick) quick->onClick();
      std::printf("split: quick picked\n");
      if (go && go->onClick) go->onClick();
      std::printf("split: started\n");
      auto* sign = static_cast<ui::SignView*>(byText(sp, "moving sign"));
      check(sign && sign->hidden(), "Split sheet: no sign before the work");
      r.waitJobs(60);
      // the split runs as chained jobs (read, split, write): the pool can be idle for a moment between them
      for (int i = 0; i < 300 && ai->lastSplitInfo.empty(); ++i) r.waitJobs(0.2);
      check(ai->lastSplitInfo.rfind("4 stems", 0) == 0, "Split sheet: Quick split wrote 4 stems (" + ai->lastSplitInfo + ")");
      check(sign && sign->hidden() && !sign->running(), "Split sheet: the prism is gone when the stems are there");
      sign->work(ui::Sign::Prism, 0.6f);
      r.settle();
      r.shot("split-prism");
      sign->rest();
      r.settle();
      r.shot("split-listen");
      if (!songPath.empty() && ai->bridge.song()) {
        song::Song& s = *ai->bridge.song();
        song::Engine& en = r.app->arrangement()->engine();
        auto button = [&](size_t row) {  // the play button in the row of the nth lane
          static const char* L[] = {"lane Original", "lane Drums", "lane Bass", "lane Vocals", "lane Other"};
          ui::View* lane = r.find(sp, L[row]);
          return lane ? static_cast<ui::Button*>(lane->parent()->children()[1].get()) : nullptr;
        };
        auto toggle = [&](size_t row) { return static_cast<ui::Toggle*>(button(row)->parent()->children()[0].get()); };
        check(s.tracks.size() == tracksAtSplit && button(0) && button(4), "after the split nothing is added yet: a row for the original and each stem");
        const int p0 = en.previewsPlayed;
        button(1)->onClick();
        check(en.previewsPlayed == p0 + 1 && en.previewAt == 0 && button(1)->describe() == "■" && s.tracks.size() == tracksAtSplit, "Drums plays from the start");
        r.settle(1);
        button(2)->onClick();
        check(en.previewsPlayed == p0 + 2 && std::fabs(en.previewAt - 1) < .1 && button(1)->describe() == "▶" && button(2)->describe() == "■",
              "Bass goes on from the same place (" + std::to_string(en.previewAt) + " s), Drums stops");
        r.shot("split-playing");
        button(0)->onClick();
        check(std::fabs(en.previewAt - 1) < .3 && button(0)->describe() == "■", "so does the original");
        const SkRect lr = r.find(sp, "lane Vocals")->winRect();
        r.app->pointer({PointerEvent::Down, lr.centerX(), lr.centerY(), 0, 1, 0});
        r.app->pointer({PointerEvent::Up, lr.centerX(), lr.centerY(), 0, 1, 0});
        check(std::fabs(en.previewAt - mixA.seconds() / 2) < .1 && button(3)->describe() == "■", "a click in the waveform plays it from there");
        button(3)->onClick();
        check(button(3)->describe() == "▶", "the button stops it");
        button(3)->onClick();
        r.settle(mixA.seconds() / 2 + .3);
        check(button(3)->describe() == "▶", "at its end it stops by itself");
        {  // two results: the one before (only Other, from Unmix) against this one
          auto* two = static_cast<frame::SegRow*>(r.find(sp, "choice result"));
          check(two && two->value() == "new", "after a second split both results are there, the new one shown");
          button(0)->onClick();
          r.settle(.5);
          const int p1 = en.previewsPlayed;
          if (two) two->pick("last");
          r.waitJobs();
          check(!r.find(sp, "lane Drums") && r.find(sp, "lane Other") && en.previewsPlayed == p1 + 1 && en.previewAt > .3 && button(0)->describe() == "■",
                "the last result goes on from the same place (" + std::to_string(en.previewAt) + " s)");
          r.shot("split-compare");
          two = static_cast<frame::SegRow*>(r.find(sp, "choice result"));
          check(two && two->value() == "last", "and the switch says which one it is");
          if (two) two->pick("new");
          r.waitJobs();
          check(r.find(sp, "lane Drums") && button(0)->describe() == "■", "back to the new one");
          button(0)->onClick();
        }
        for (size_t i = 1; i < 5; ++i) if (!toggle(i)->on()) { toggle(i)->setOn(true); toggle(i)->onChange(true); }
        // two of the four, then all of them
        for (size_t i : {2, 4}) { toggle(i)->setOn(false); toggle(i)->onChange(false); }
        auto* add2 = static_cast<ui::Button*>(r.find(sp, "Add 2 tracks"));
        check(add2 != nullptr, "the button says how many become tracks");
        for (size_t i : {2, 4}) { toggle(i)->setOn(true); toggle(i)->onChange(true); }
        button(1)->onClick();
        const int stops = en.previewStops;
        if (auto* add = static_cast<ui::Button*>(r.find(sp, "Add 4 tracks"))) add->onClick();
        r.settle();
        check(en.previewStops > stops && !r.win().hasLayer(sp), "Add stops the sound and closes the window");
        bool named = s.tracks.size() == tracksAtSplit + 4;
        for (size_t i = tracksAtSplit; named && i < s.tracks.size(); ++i)
          named = s.tracks[i].kind == "audio" && s.tracks[i].clips.size() == 1 && s.tracks[i].clips[0].start == 0 && !s.tracks[i].clips[0].buf.empty() &&
                  s.audio.count(s.tracks[i].clips[0].buf);
        check(named && s.tracks[tracksAtSplit].name == "Drums", "split stems became 4 new audio tracks from the start (" +
                                                                    (s.tracks.empty() ? "" : s.tracks.back().name) + ")");
        // save + reopen keeps them (the stems go into the .421 as FLAC parts)
        std::string err2;
        const std::string sp421 = (root / "with-stems.421").string();
        check(s.save(sp421, err2), "song with stems saved " + err2);
        song::Song back;
        check(back.open(sp421, err2) && back.tracks.size() == tracksAtSplit + 4 && back.tracks.back().kind == "audio" &&
                  back.audio.count(back.tracks.back().clips[0].buf),
              "reopened: the stem tracks and their audio are in the file " + err2);
        check(ai->bridge.undo() && s.tracks.size() == tracksAtSplit, "one undo takes all 4 stem tracks back");
      }
      r.shot("split-done");
    }
    r.closeAll();
    // AI voices: sing the song.wav with a built-in voice through the screen (stand-in graphs, no download)
    {
      ai->voice.encRun = [](const std::vector<std::pair<std::string, const Tensor*>>&, std::vector<Tensor>& o, std::string&) {
        Tensor t;
        t.shape = {1, 256};
        t.data.assign(256, .1f);
        o = {t};
        return true;
      };
      ai->voice.convRun = [](const std::vector<std::pair<std::string, const Tensor*>>& in, std::vector<Tensor>& o, std::string&) {
        Tensor t;
        t.shape = {1, 1, in[0].second->shape[2] * 256};
        t.data.assign((size_t)t.shape[2], 0.f);
        for (size_t i = 0; i < t.data.size(); ++i) t.data[i] = (float)(.3 * std::sin(i * .05));
        o = {t};
        return true;
      };
      const size_t tracksBefore = !songPath.empty() && ai->bridge.song() ? ai->bridge.song()->tracks.size() : 0;
      ui::View* vv = ai->openVoices((root / "song.wav").string());
      r.settle();
      r.shot("voices");
      std::function<ui::View*(ui::View*, const std::string&)> byText = [&](ui::View* v, const std::string& s) -> ui::View* {
        if (v->describe() == s) return v;
        for (auto& k : v->children()) if (auto* f = byText(k.get(), s)) return f;
        return nullptr;
      };
      auto* go = static_cast<ui::Button*>(byText(vv, "Sing with this voice"));
      check(go && byText(vv, "Low blend"), "AI voices screen lists the built-in voices");
      if (go && go->onClick) go->onClick();
      r.waitJobs(60);
      check(ai->lastVoiceInfo.rfind("sung with Low blend", 0) == 0, "AI voices: the recording is sung with Low blend (" + ai->lastVoiceInfo + ")");
      if (!songPath.empty() && ai->bridge.song()) {
        song::Song& s = *ai->bridge.song();
        check(s.tracks.size() == tracksBefore + 1 && s.tracks.back().name == "Low blend voice" && s.tracks.back().kind == "audio" &&
                  s.tracks.back().clips.size() == 1,
              "AI voices: the sung take is a new audio track");
        check(ai->bridge.undo() && s.tracks.size() == tracksBefore, "undo takes the sung track back");
      }
      r.shot("voices-done");
      ai->voice.encRun = nullptr;
      ai->voice.convRun = nullptr;
    }
    r.closeAll();
    // samples
    ai->samples.addFolder((root / "samples").string());
    r.app->frame().cmds.run("smp.panel");
    r.settle();
    r.waitJobs(60);
    check(ai->samples.todo() == 0 && fs::exists(root / "state" / "samples.json"), "Samples: listened in the background and saved");
    r.shot("samples");
    r.closeAll();
    // Cortex (no network in this build: says so)
    r.app->frame().cmds.run("inst.cortex.models");
    r.waitJobs(10);
    r.shot("cortex");
    r.closeAll();
    // idle: no frames once everything closed and no job runs
    r.settle(1);
    int drawn = 0;
    for (int i = 0; i < 60; ++i) { r.now += 1 / 60.0; drawn += r.app->needsFrame(r.now); }
    check(drawn == 0, "idle afterwards: no frames (" + std::to_string(drawn) + ")");
  }

  talkTest();
  skillsTest((root / "skills").string(), out);

  // ---- optional: a real model through ONNX Runtime
  if (const char* lib = std::getenv("FN_ORT_LIB")) {
    std::string err;
    OnnxRuntime* rt = OnnxRuntime::load(lib, err);
    check(rt != nullptr, "ONNX Runtime loads (" + (rt ? rt->version() : err) + ")");
    const char* model = std::getenv("FN_STEM_MODEL");
    const char* wav = std::getenv("FN_STEM_WAV");
    if (rt && model && wav) {
      auto sess = rt->open(model, 4, err);
      check(sess != nullptr, "HTDemucs opens: " + err);
      Audio in;
      readWav(wav, in, err);
      in = resample(stereo(in), 44100);
      for (auto& c : in.ch) c.resize(std::min(c.size(), (size_t)44100 * 12));
      ModelRun run = [&](const std::vector<std::pair<std::string, const Tensor*>>& x, std::vector<Tensor>& o, std::string& e) {
        auto named = x;
        named[0].first = sess->inputs().at(0);
        return sess->run(named, {sess->outputs().at(0)}, o, e);
      };
      std::vector<Audio> st;
      const auto t0 = std::chrono::steady_clock::now();
      bool ok = sess && StemSplitter::demucs(*stemModel("n4"), run, in, {}, st, nullptr, no, err);
      const double t = ms(t0);
      check(ok, "HTDemucs splits 12 s (" + std::to_string((int)t) + " ms) " + err);
      if (ok) {
        for (size_t k = 0; k < st.size(); ++k) writeWav((root / ("real-" + stemModel("n4")->stems[k] + ".wav")).string(), st[k], err);
        check(maxDiff(sumOf(st, in.frames()), in) < .25, "HTDemucs stems add up to about the mix");
      }
    }
  }

  std::printf("%d checks, %d failed\n", gChecks, gFails);
  return gFails ? 1 : 0;
}
