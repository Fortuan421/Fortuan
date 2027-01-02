// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the start after a crash: what is known about it (crash/crash.h), what the person was doing in their own
// words, and one large button that sends it and goes on (Ilja, 31 Dec 2026: "ask once after a crash"). Nothing goes without
// that press, or without Always in Settings, and what goes out can be read first. What could not be sent waits in crash-unsent.json for the next start.
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>

#include "ai/ai.h"
#include "ai/net.h"
#include "arrange/arrange.h"
#include "core/app_core.h"
#include "core/ui/text_area.h"
#include "core/ui/theme.h"
#include "core/ui/win_tab.h"
#include "crash/crash.h"
#include "feedback/feedback.h"
#include "frame/frame.h"
#include "mixer/mixer.h"
#include "pianoroll/piano_roll.h"
#include "song/song.h"

namespace fn::feedback {
namespace {
using namespace fn::ui;

std::filesystem::path waiting(AppCore& app) {
  const std::string p = app.ui().host().settingsDir() + "/crash-unsent.json";
  return std::filesystem::path(std::u8string(p.begin(), p.end()));
}

}  // namespace

void send(AppCore& app, const std::string& body, const std::string& said, std::function<void(int)> done, bool keep) {
  std::error_code ec;
  if (!app.ai() || !app.ai()->http) return;
  if (keep) { std::ofstream f(waiting(app), std::ios::binary | std::ios::trunc); f << body; }  // first of all: the app may close or crash again
  ai::HttpRequest r;
  r.method = "POST";
  r.url = server + "/api/crashes";
  r.body = body;
  r.timeoutS = 15;
  r.headers = {{"Cache-Control", "no-cache"}, {"Content-Type", "application/json"}};
  AppCore* a = &app;
  app.ai()->work([http = app.ai()->http.get(), r, a, said, done, keep](ai::Jobs::Cancel) -> std::function<void()> {
    const ai::HttpResponse got = http->send(r);
    const int status = got.status;
    // What the server calls the report, unreadable: a later version can say that it is fixed (trouble.cpp)
    const std::string id = status / 100 == 2 ? frame::Json::parse(got.body).get("id") : "";
    const std::string mark = id.empty() ? "" : ai::sha256(id.data(), id.size()).substr(0, 12);
    return [a, status, said, mark, done, keep] {
      const bool sent = status / 100 == 2;
      std::error_code ec;
      if (keep && (sent || status == 400 || status == 413)) std::filesystem::remove(waiting(*a), ec);  // one that is refused is not sent for ever
      if (!mark.empty()) {
        frame::Json l = a->frame().prefs.get("reports.sent");
        if (l.type != frame::Json::Arr) l = frame::Json::array();
        l.push(frame::Json(mark));
        while (l.a.size() > 50) l.a.erase(l.a.begin());
        a->frame().prefs.set("reports.sent", l);
      }
      if (!said.empty()) a->frame().notices.post(sent ? said : "Report not sent. Fortuan tries again at next start", sent ? 1 : 2, frame::Notices::Loud);
      if (done) done(status);
    };
  });
}

namespace {
constexpr const char* kThanks = "Crash report sent. Thank you";

class CrashWindow : public Box {
 public:
  static constexpr float kW = 440, kIn = kW - 36;
  CrashWindow(AppCore& app, crash::Report r, const std::string& body, std::function<void(int)> done)
      : Box(Box::Panel2, kWindowCorner, true), fApp(app), fR(std::move(r)), fDone(std::move(done)) {
    question = true;
    outset = 12;
    width(kW).padding(18).gap(12);
    add<Label>(fR.kind == "froze" ? "Fortuan stopped answering" : "Fortuan crashed", 4, Label::Ink, 600);
    add<Label>(body, 2, Label::Lab);
    add<Label>("What were you doing?", 2, Label::Ink);
    fNote = add<TextArea>("", "You can leave this empty", kIn, 62.f, 1500);
    fNote->onSend = [this] { finish(true); };
    fWhat = add<ScrollView>();
    fWhat->height(150);
    fWhat->content()->padding(8);
    fWhat->content()->add<Label>(crash::asText(fR), 1, Label::Lab)->table();
    fWhat->setHidden(true);
    View* line = add<View>();
    line->row().alignItems(1).gap(7);
    fSafe = line->add<Toggle>(app.frame().safeMode(), [](bool) {});
    line->add<Label>("Start in safe mode", 1, Label::Lab)->oneLine();
    line->add<View>()->grow();
    Button* show = line->add<Button>("Show report", [this] { fWhat->setHidden(!fWhat->hidden()); relayout(); });
    show->quiet = true;
    show->tip = "All that is sent. Never your songs or their names";
    Button* go = add<Button>("Send report", [this] { finish(true); });
    go->height(42);
    go->setOn(true);
    View* foot = add<View>();
    foot->row().alignItems(1).gap(7);
    fAlways = foot->add<Toggle>(false, [](bool) {});
    foot->add<Label>("Always send these", 1, Label::Lab)->oneLine();
    foot->add<View>()->grow();
    foot->add<Button>("Don't send", [this] { finish(false); })->quiet = true;
  }
  bool canFocus() const override { return true; }
  bool key(const KeyEvent& e) override {
    if (e.key == Key::Escape) { finish(false); return true; }
    if (e.key == Key::Enter) { finish(true); return true; }
    return e.key != Key::Tab;
  }
  std::string describe() const override { return "Crash report"; }

 private:
  void finish(bool sends) {
    if (!fDone) return;
    const auto done = std::exchange(fDone, nullptr);
    AppCore& app = fApp;
    const std::string body = sends ? crash::bodyOf(fR, fNote->value()) : "";
    if (sends && fAlways->on()) app.frame().prefs.set("crash.reports", frame::Json(std::string("always")));
    const int start = fSafe->on() ? 0 : 1;
    window()->closeLayer(this);
    done(start);
    if (!body.empty()) send(app, body, kThanks);
  }
  AppCore& fApp;
  crash::Report fR;
  std::function<void(int)> fDone;
  TextArea* fNote = nullptr;
  ScrollView* fWhat = nullptr;
  Toggle *fSafe = nullptr, *fAlways = nullptr;
};
}  // namespace

void installCrash(AppCore& app) {
  AppCore* a = &app;
  crash::about(app.ui().host().systemName(), app.ui().host().backendName() + ", " + app.ui().host().cardName());
  crash::names = [a] {
    std::vector<std::string> v;
    const ArrangeScreen* A = a->arrangement();
    if (!A || !A->song()) return v;
    for (auto& t : A->song()->tracks) { v.push_back(t.name); for (auto& c : t.clips) v.push_back(c.name); }
    for (auto& s : A->song()->sections) v.push_back(s.name);
    v.push_back(A->song()->name);
    return v;
  };
  crash::state = [a] {
    ArrangeScreen* A = a->arrangement();
    if (!A || !A->song()) return std::string("no song");
    std::string s = std::to_string(A->song()->tracks.size()) + " tracks, " + (A->playing() ? "playing" : "stopped");
    if (A->mode() == ArrangeScreen::Mode::Live) s += ", Live";
    if (A->mixer() && !A->mixer()->hidden()) s += ", Mixer open";
    if (A->pianoRoll() && A->pianoRoll()->isOpen()) s += ", piano roll open";
    return s;
  };
  app.frame().askCrash = [a](const std::string& body, std::function<void(int)> done) {
    if (!crash::last()) return false;
    crash::Report r = *crash::last();
    crash::setLast(nullptr);  // one question for one crash
    if (const std::string how = a->frame().prefs.text("crash.reports"); how != "ask") {
      if (how == "always") send(*a, crash::bodyOf(r, ""), kThanks);
      return false;  // only the question how to start
    }
    View* v = a->ui().openLayer(std::make_unique<CrashWindow>(*a, std::move(r), body, std::move(done)), {0, 0}, true);
    a->ui().focus(v);
    return true;
  };
  app.frame().sendWaiting = [a] {
    std::ifstream f(waiting(*a), std::ios::binary);
    const std::string body((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    f.close();
    // it waits because somebody pressed Send (or chose Always); a report of sound gaps that waits here is from an older version
    const bool may = body.find("\"kind\":\"late\"") != std::string::npos || body.find("\"kind\":\"slow\"") != std::string::npos ? a->frame().prefs.flag("trouble.auto") : a->frame().prefs.text("crash.reports") != "never";
    if (!body.empty() && may) send(*a, body, "");
    sayFixed(*a);
  };
}

}  // namespace fn::feedback
