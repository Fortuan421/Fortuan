// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "frame/windows_more.h"
#include "frame/changes.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <sstream>

#include "core/ui/value_table.h"
#include "core/ui/win_tab.h"

namespace fn::frame {
using namespace ui;

namespace {
std::string lower(std::string s) {
  for (char& c : s) c = (char)std::tolower((unsigned char)c);
  return s;
}

class PopBox : public Box {
 public:
  PopBox(float w) : Box(Box::Panel2, 8, true) { width(w).padding(14).gap(8); outset = 14; }
  bool key(const KeyEvent& e) override {
    if (e.key == Key::Escape) { window()->closeLayer(this); return true; }
    return false;
  }
};

// ---- CPU and frame box: refreshed by one wake a second while open
class CpuView : public PopBox {
 public:
  CpuView(PerfRecorder& r, double hz, std::function<double()> load, std::function<std::vector<std::string>()> eng, std::function<std::string()> lat,
          std::function<void()> report)
      : PopBox(300), fRec(r), fHz(hz), fLoad(std::move(load)), fEng(std::move(eng)), fLat(std::move(lat)) {
    addFloatPill(this, "CPU and frames");
    fBig = add<Label>("", 4, Label::Ink, 600);
    fBig->mono();
    fBar = add<Box>(Box::Display, 3);
    fBar->height(8);
    fFill = fBar->add<Box>(Box::Line, 3);
    fFill->height(8);
    fGrid = add<ValueTable>(12);
    fNote = add<Label>("", 1, Label::Mut);
    fNote->lines(2);
    View* row = add<View>();
    row->row().gap(8).justify(2);
    if (report) row->add<Button>("Performance test…", [this, report] { window()->closeLayer(this); report(); });
    row->add<Button>("Close", [this] { window()->closeLayer(this); });
    refresh();
  }
  void wake(double) override { refresh(); }
  void refresh() {
    CpuNumbers n = cpuNumbers(fRec, fHz);
    char b[256];
    // the big number is the one the transport bar shows: the sound engine; without an engine, the drawing
    const double eng = fLoad ? fLoad() : -1, big = eng >= 0 ? eng : n.load;
    std::snprintf(b, sizeof b, "%s %.0f %%", eng >= 0 ? "Sound" : "Drawing", big);
    fBig->setText(b);
    float pct = (float)std::clamp(big, 0.0, 100.0);
    fFill->widthPct(std::max(1.f, pct));
    std::string t;
    std::snprintf(b, sizeof b, "Drawing load     %5.0f %%\nFrames a second  %6.1f\nUI ms (median)   %6.2f\nUI ms (95 %%)     %6.2f\nDropped frames   %6d\n", n.load, n.fps, n.uiP50, n.uiP95, n.dropped);
    t = b;
    if (fLat) t += "Latency          " + fLat() + "\n";
    if (fEng) for (auto& l : fEng()) t += l + "\n";
    fGrid->setText(t);
    fNote->setText(n.frames == 0 ? "Nothing was drawn in the last 5 s: the screen rests while nothing changes."
                                 : n.dropped > 0 ? "Some frames came late in the last 5 s." : "Every frame on time in the last 5 s.");
    relayout();
    if (window()) wakeAt(window()->now() + 1.0);
  }

 private:
  PerfRecorder& fRec;
  double fHz;
  std::function<double()> fLoad;
  std::function<std::vector<std::string>()> fEng;
  std::function<std::string()> fLat;
  Label *fBig, *fNote;
  ValueTable* fGrid;
  Box *fBar, *fFill;
};

}  // namespace

// ---------------------------------------------------------------- CPU box

CpuNumbers cpuNumbers(const PerfRecorder& r, double hz, double seconds) {
  PerfSummary s = r.lastSeconds(seconds);
  CpuNumbers n;
  n.frames = s.frames;
  n.dropped = s.dropped;
  n.fps = s.fps;
  n.uiP50 = s.uiP50;
  n.uiP95 = s.uiP95;
  double budget = 1000.0 / (hz > 0 ? hz : 60);
  n.load = s.frames ? 100.0 * s.uiP50 / budget : 0;
  return n;
}

View* openCpuBox(Window& w, PerfRecorder& r, double hz, std::function<double()> load, std::function<std::vector<std::string>()> eng,
                 std::function<std::string()> lat, std::function<void()> report) {
  auto v = std::make_unique<CpuView>(r, hz, std::move(load), std::move(eng), std::move(lat), std::move(report));
  CpuView* p = v.get();
  View* l = w.openLayer(std::move(v), {std::max(8.f, w.size().width() - 320), 44}, false, true);
  p->wakeAt(w.now() + 1.0);
  return l;
}

// ---------------------------------------------------------------- wiring

std::string snapForArrangement(const std::string& v) {
  if (v == "off") return "Off";
  if (v == "bar") return "1 bar";
  return v.empty() ? "auto" : v;
}

void installMore(AppFrame& f, MoreHooks h) {
  AppFrame* F = &f;
  auto C = [F](const char* id, const char* title, const char* group, std::function<void()> run, const char* kw) {
    CommandDef d;
    d.id = id; d.title = title; d.group = group; d.run = std::move(run); d.keywords = kw;
    F->cmds.add(std::move(d));
  };
  C("view.cpu", "CPU and frame box", "View", [F] {
      openCpuBox(F->window(), F->perf, F->host().displayHz() > 0 ? F->host().displayHz() : 60,
                 [F] { return F->engineLoad ? F->engineLoad() : -1.0; },
                 [F] { return F->engineLines ? F->engineLines() : std::vector<std::string>{}; },
                 [F] {
                   std::string b = F->prefs.text("audio.buffer"), r = F->prefs.text("audio.sampleRate");
                   std::string more;
                   if (const double ms = F->upsampleMs ? F->upsampleMs() : 0; ms > 0) { char u[48]; std::snprintf(u, sizeof u, " + %.1f ms upsampling", ms); more = u; }
                   if (b == "auto") return "automatic buffer" + more;
                   double rate = r == "auto" ? 48000 : std::atof(r.c_str());
                   int n = std::atoi(b.c_str());
                   if (const int real = F->engineBlock ? F->engineBlock() : 0; real > 0) n = real;  // the card may not take the chosen size
                   char t[64];
                   std::snprintf(t, sizeof t, "%.1f ms (%d samples)", 1000.0 * n / (rate > 0 ? rate : 48000), n);
                   return t + more;
                 },
                 [F] { F->cmds.run("view.performance"); });
    }, "cpu load fps dropped performance");
  changeRunner() = [F](const std::string& what) {  // "Show me" of a big change
    if (what.rfind("settings:", 0) == 0) openSettings(F->window(), F->prefs, [F](const std::string& id) { F->cmds.run(id); }, what.substr(9));
    else F->cmds.run(what);
  };
  C("help.whatsNew", "What is new", "Help", [F] {
      openChanges(F->window(), F->updater);
    }, "update notes release changes changelog");
  // rows whose native code is on main: Snap and Follow reach the arrangement
  auto apply = [F, h](const std::string& id) {
    if (id == "arrange.snap" && h.snap) h.snap(snapForArrangement(F->prefs.text("arrange.snap")));
    if (id == "arrange.follow" && h.follow) h.follow(F->prefs.flag("arrange.follow"));
    if ((id.rfind("arrange.ph", 0) == 0 || id == "arrange.loopColor") && h.playhead) h.playhead();
    if ((id == "arrange.followMode" || id == "arrange.followResume") && h.followHow) h.followHow(F->prefs.text("arrange.followMode"), F->prefs.flag("arrange.followResume"));
  };
  apply("arrange.snap");
  apply("arrange.follow");
  apply("arrange.followMode");
  apply("arrange.phStyle");
  f.prefs.observe(apply);
  f.cmds.install(f.window());
}

}  // namespace fn::frame
