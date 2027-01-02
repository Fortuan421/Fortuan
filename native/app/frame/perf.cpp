// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "frame/perf.h"
#include "frame/store.h"

#include <algorithm>
#include <cstdio>

#include "core/ui/win_tab.h"
#include "yoga/Yoga.h"

namespace fn::frame {
using namespace ui;

static double pct(std::vector<double> v, double p) {
  if (v.empty()) return 0;
  std::sort(v.begin(), v.end());
  return v[std::min(v.size() - 1, (size_t)(p * (v.size() - 1) + 0.5))];
}

void PerfRecorder::frame(const FrameTiming& t, double dirty) {
  if (fFrames.size() < 600000) fFrames.push_back({t, (float)dirty});
}

void PerfRecorder::beginSegment(const std::string& name) {
  if (fOpen) endSegment();
  fSegFrom = fFrames.size();
  fSegName = name;
  fOpen = true;
}

PerfSummary PerfRecorder::endSegment() {
  PerfSummary s = summary(fSegName, fSegFrom, fFrames.size());
  if (fOpen) fDone.push_back(s);
  fOpen = false;
  return s;
}

PerfSummary PerfRecorder::summary(const std::string& name, size_t from, size_t to) const {
  PerfSummary s;
  s.name = name;
  to = std::min(to, fFrames.size());
  if (from >= to) return s;
  std::vector<double> iv, ui;
  double gpu = 0, dirty = 0;
  int gn = 0;
  for (size_t i = from; i < to; ++i) {
    const FrameTiming& t = fFrames[i].t;
    if (t.intervalMs > 0 && i > from) { iv.push_back(t.intervalMs); s.seconds += t.intervalMs / 1000; }
    ui.push_back(t.cpuMs);
    if (t.gpuMs >= 0) { gpu += t.gpuMs; ++gn; }
    dirty += fFrames[i].dirty;
    if (t.intervalMs > 1.5 * 1000.0 / fHz) ++s.dropped;
  }
  s.frames = (int)(to - from);
  s.fps = s.seconds > 0 ? iv.size() / s.seconds : 0;
  s.intervalP50 = pct(iv, 0.5);
  s.intervalP95 = pct(iv, 0.95);
  s.intervalMax = iv.empty() ? 0 : *std::max_element(iv.begin(), iv.end());
  s.uiP50 = pct(ui, 0.5);
  s.uiP95 = pct(ui, 0.95);
  s.uiMax = ui.empty() ? 0 : *std::max_element(ui.begin(), ui.end());
  s.gpuAvg = gn ? gpu / gn : -1;
  s.dirtyShare = dirty / (to - from);
  return s;
}

PerfSummary PerfRecorder::lastSeconds(double sec) const {
  double t = 0;
  size_t i = fFrames.size();
  while (i > 0 && t < sec * 1000) t += fFrames[--i].t.intervalMs;
  return summary("last " + std::to_string((int)sec) + " s", i, fFrames.size());
}

Json PerfSummary::toJson() const {
  Json j = Json::object();
  j.set("name", name).set("frames", frames);
  j.set("seconds", seconds);
  j.set("fps", fps);
  j.set("intervalP50", intervalP50);
  j.set("intervalP95", intervalP95);
  j.set("intervalMax", intervalMax);
  j.set("uiP50", uiP50);
  j.set("uiP95", uiP95);
  j.set("uiMax", uiMax);
  j.set("gpuAvg", gpuAvg);
  j.set("dropped", dropped);
  j.set("dirtyShare", dirtyShare);
  return j;
}

std::string PerfSummary::line() const {
  char gpuTxt[24], b[256];
  if (gpuAvg < 0) std::snprintf(gpuTxt, sizeof gpuTxt, "n/a");
  else std::snprintf(gpuTxt, sizeof gpuTxt, "%.2f ms", gpuAvg);
  std::snprintf(b, sizeof b, "%-22s %6.1f fps  frame p95 %5.1f ms  UI p50 %4.2f p95 %4.2f ms  GPU %s  dropped %d  redrawn %2.0f %%",
                name.c_str(), fps, intervalP95, uiP50, uiP95, gpuTxt, dropped, dirtyShare * 100);
  return b;
}

std::string makeReport(const ReportHeader& h, const PerfRecorder& r) {
  std::string o = "Fortuan Native " + h.version + " · " + h.platform + " · " + h.backend + " · " + h.window;
  char b[64];
  std::snprintf(b, sizeof b, " · display %.0f Hz\n", h.displayHz);
  o += b;
  o += "frames recorded: " + std::to_string(r.count()) + "\n";
  o += r.whole().line() + "\n";
  for (auto& s : r.segments()) o += "  " + s.line() + "\n";
  for (auto& e : h.extra) o += e + "\n";
  return o;
}

Json makeReportJson(const ReportHeader& h, const PerfRecorder& r) {
  Json j = Json::object();
  j.set("version", h.version).set("platform", h.platform).set("backend", h.backend).set("window", h.window);
  j.set("displayHz", h.displayHz);
  j.set("all", r.whole().toJson());
  Json st = Json::array();
  for (auto& s : r.segments()) st.push(s.toJson());
  j.set("steps", std::move(st));
  Json ex = Json::array();
  for (auto& e : h.extra) ex.push(e);
  j.set("extra", std::move(ex));
  return j;
}

// ---- benchmark

void Benchmark::run(std::vector<BenchStep> steps, std::function<void()> done) {
  fSteps = std::move(steps);
  fDone = std::move(done);
  fIdx = -1;
  fRunning = true;
  fRec.clear();
}

bool Benchmark::tick(double now) {
  if (!fRunning || fIn) return fRunning;  // a step's own action must not drive the clock
  struct G { bool& f; G(bool& x) : f(x) { f = true; } ~G() { f = false; } } g(fIn);
  if (fIdx >= 0 && now - fT0 < fSteps[fIdx].seconds) return true;
  if (fIdx >= 0) {
    fRec.endSegment();
    if (fSteps[fIdx].end) fSteps[fIdx].end();
  }
  if (++fIdx >= (int)fSteps.size()) {
    fRunning = false;
    if (fDone) fDone();
    return false;
  }
  fT0 = now;
  fRec.beginSegment(fSteps[fIdx].name);
  if (fSteps[fIdx].start) fSteps[fIdx].start();
  return true;
}

// ---- window

namespace {
class PerfView : public Box {
 public:
  PerfView(PerfRecorder& r, Prefs& prefs, std::function<ReportHeader()> hdr, PerfPage page, std::function<void()> cpuBox)
      : Box(Box::Panel2, 8, true), fRec(r), fPrefs(prefs), fHdr(std::move(hdr)), fPage(std::move(page)) {
    width(640).padding(16).gap(10);
    outset = 14;
    addFloatPill(this, "Performance test");
    View* top = add<View>();
    top->row().gap(8).alignItems(1);
    top->add<Label>("Test", 2, Label::Ink);
    fKind = top->add<Button>(testName(), [this] { pick(); });
    fKind->drop();
    fKind->width(300);
    top->add<View>()->grow();
    Button* run = top->add<Button>("Run test", [this] {
      if (!fPage.run) return;
      const auto go = fPage.run;
      const int k = test();
      const bool trace = fPage.canTrace && fPrefs.flag("perf.trace");
      window()->closeLayer(this);
      go(k, trace);
    });
    run->setOn(true);
    run->setEnabled(!fPage.tests.empty());
    View* opts = add<View>();
    opts->row().gap(7).alignItems(1);
    tick(opts, "performance.hud", "Frame-rate read-out");
    if (fPage.canTrace) tick(opts, "perf.trace", "Instruments trace (needs Xcode)");
    opts->add<View>()->grow();
    if (cpuBox) opts->add<Button>("CPU box", [this, cpuBox] { window()->closeLayer(this); cpuBox(); });
    fScroll = add<ScrollView>();
    fScroll->height(190);
    fScroll->content()->padding(8);
    fText = fScroll->content()->add<Label>("", 2, Label::Lab);
    fText->table();  // a report in columns made with spaces
    add<Label>("Reports for Fortuan", 2, Label::Ink, 600);
    View* autoRow = add<View>();
    autoRow->row().gap(7).alignItems(1);
    fAuto = tick(autoRow, "trouble.auto", "Send performance reports automatically");
    autoRow->add<View>()->grow();
    autoRow->add<Label>("Sent together, at most every 3 days", 1, Label::Lab)->oneLine();
    View* foundRow = add<View>();
    foundRow->row().gap(8).alignItems(1);
    fFound = foundRow->add<Label>("", 2, Label::Lab);
    fFound->oneLine();
    foundRow->add<View>()->grow();
    fShow = foundRow->add<Button>("Show", [this] { fShowing = !fShowing; fScroll->scrollTo(0); refresh(); });
    fShow->width(110);
    fSend = foundRow->add<Button>("Send now", [this] { if (fPage.sendFound) fPage.sendFound(); refresh(); });
    View* foot = add<View>();
    foot->row().gap(8).justify(2);
    foot->add<Button>("Copy report", [this] { window()->host().setClipboardText(shown()); window()->notify("Report copied", 1); });
    foot->add<Button>("Close", [this] { window()->closeLayer(this); });
    refresh();
  }
  bool key(const KeyEvent& e) override {
    if (e.key == Key::Escape) { window()->closeLayer(this); return true; }
    return false;
  }
  void wake(double now) override { refresh(); }
  Label* text() const { return fText; }

 private:
  Toggle* tick(View* row, const char* id, const char* words) {
    const std::string key = id;
    Toggle* t = row->add<Toggle>(fPrefs.flag(key), [this, key](bool on) { fPrefs.set(key, Json(on)); });
    row->add<Label>(words, 1, Label::Lab)->oneLine();
    return t;
  }
  int test() const {
    const int n = (int)fPage.tests.size();
    return n ? std::clamp((int)fPrefs.number("perf.test"), 0, n - 1) : 0;
  }
  std::string testName() const { return fPage.tests.empty() ? "No test in this build" : fPage.tests[test()]; }
  void pick() {
    std::vector<ui::MenuItem> items;
    for (int i = 0; i < (int)fPage.tests.size(); ++i) {
      ui::MenuItem m;
      m.label = fPage.tests[i];
      m.check = true;
      m.checked = i == test();
      m.run = [this, i] { fPrefs.set("perf.test", Json((double)i)); fKind->setText(testName()); };
      items.push_back(std::move(m));
    }
    if (items.empty()) return;
    const SkRect r = fKind->winRect();
    openMenu(*window(), std::move(items), {r.left(), r.bottom() + 2}, this);
  }
  // the live numbers, or all that a send would carry
  std::string shown() const {
    if (fShowing) return fPage.foundText ? fPage.foundText() : "";
    ReportHeader h = fHdr ? fHdr() : ReportHeader{};
    std::string t = fRec.lastSeconds(10).line() + "\n\n";
    for (auto& g : fRec.segments()) t += g.line() + "\n";
    for (auto& e : h.extra) t += e + "\n";
    return t;
  }
  void refresh() {
    const bool any = fPage.foundText && !fPage.foundText().empty();
    if (!any) fShowing = false;
    fFound->setText(fPage.found ? fPage.found() : "Nothing collected");
    fShow->setText(fShowing ? "Live numbers" : "Show");
    fShow->setEnabled(any);
    fSend->setEnabled(any);
    if (fAuto->on() != fPrefs.flag("trouble.auto")) fAuto->setOn(fPrefs.flag("trouble.auto"), false);
    fText->setText(shown());
    if (window()) wakeAt(window()->now() + 1.0);  // one wake a second while open (idle frames are not drawn)
  }
  PerfRecorder& fRec;
  Prefs& fPrefs;
  std::function<ReportHeader()> fHdr;
  PerfPage fPage;
  Label *fText, *fFound;
  Button *fKind, *fShow, *fSend;
  Toggle* fAuto;
  ScrollView* fScroll;
  bool fShowing = false;
};
}  // namespace

View* openPerformance(Window& w, PerfRecorder& r, Prefs& prefs, std::function<ReportHeader()> header, PerfPage page,
                      std::function<void()> cpuBox) {
  auto v = std::make_unique<PerfView>(r, prefs, std::move(header), std::move(page), std::move(cpuBox));
  PerfView* p = v.get();
  p->winId = "performance";
  p->floats = true;
  View* l = w.openLayer(std::move(v), {0, 0}, true);
  p->wakeAt(w.now() + 1.0);
  return l;
}

}  // namespace fn::frame
