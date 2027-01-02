// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Feedback window (feedback/) on the whole app with a made-up server: one press and one can write, what is
// sent and what is not, no connection, taking back, the statements; and the text field of several lines.
//   fortuan_native_feedback_test --out DIR      (exit 0 = every check passed)
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>

#include "ai/ai.h"
#include "arrange/arrange.h"
#include "core/app_core.h"
#include "core/daily_run.h"
#include "core/ui/text_area.h"
#include "core/ui/widgets.h"
#include "crash/crash.h"
#include "crash/use_log.h"
#include "feedback/feedback.h"
#include "fn_version.h"
#include "frame/frame.h"
#include "include/codec/SkJpegDecoder.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkData.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/encode/SkPngEncoder.h"
#include "platform/fontmgr.h"
#include "share/learned.h"

namespace fs = std::filesystem;
using namespace fn;
using namespace fn::ui;

namespace {
int gFails = 0;
void check(bool ok, const std::string& what) {
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
  if (!ok) ++gFails;
}
struct TestHost : Host {
  std::string dir, clip, page;
  sk_sp<SkFontMgr> fm = makeSystemFontMgr();
  void requestFrame() override {}
  void setClipboardText(const std::string& s) override { clip = s; }
  std::string clipboardText() override { return clip; }
  void openFileDialog(std::function<void(std::vector<std::string>)> done) override { done({}); }
  void toggleFullScreen() override {}
  void minimize() override {}
  void quit() override {}
  std::string settingsDir() override { return dir; }
  sk_sp<SkFontMgr> fontMgr() override { return fm; }
  std::string backendName() override { return "CPU raster"; }
  std::string systemName() override { return "macOS 15.2"; }
  double displayHz() override { return 60; }
  bool openUrl(const std::string& u) override { page = u; return true; }
};

// the server: what it was asked, and whether it is there
std::mutex gM;
std::vector<ai::HttpRequest> gAsked;
int gStatus = 200;
struct FakeHttp : ai::Http {
  ai::HttpResponse send(const ai::HttpRequest& r) override {
    std::lock_guard<std::mutex> l(gM);
    if (r.url.rfind(feedback::server, 0) != 0 && r.url != "https://login.fortuan421.com/api/daily-run") return {0, "", "not here"};
    gAsked.push_back(r);
    if (gStatus == 0) return {0, "", "no route"};
    if (gStatus != 200) return {gStatus, "{\"error\":\"Too many at once. Wait a minute and send again.\"}", ""};
    if (r.method == "GET") return {200, R"({"areas":[{"id":"sound","name":"Sound","ask":"Which one?"},{"id":"new","name":"New topic","ask":"What about it?"}],"statements":[{"id":"n1","text":"A new statement."}],"tally":{}})", ""};
    if (r.method == "DELETE") return {200, "{\"gone\":true}", ""};
    return {200, "{\"id\":\"11111111-2222-3333-4444-555555555555\"}", ""};
  }
};
std::vector<ai::HttpRequest> asked() { std::lock_guard<std::mutex> l(gM); return gAsked; }
void answers(int status) { std::lock_guard<std::mutex> l(gM); gStatus = status; }

template <class F>
View* findIn(View* v, F&& f) {
  if (v->hidden()) return nullptr;
  if (f(v)) return v;
  for (auto& k : v->children()) if (View* r = findIn(k.get(), f)) return r;
  return nullptr;
}
}  // namespace

int main(int argc, char** argv) {
  std::string out = "feedback-out";
  for (int i = 1; i + 1 < argc; ++i) if (std::string(argv[i]) == "--out") out = argv[i + 1];
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  out = fs::absolute(out).string();
  fs::remove_all(out);
  fs::create_directories(out + "/state");

  {  // ---- the page's questions, and which one comes next
    feedback::Page p = feedback::builtInPage();
    check(p.areas.size() >= 5 && p.statements.size() >= 3, "the page's topics and statements are in the app");
    check(!feedback::readPage("{\"error\":\"Not found\"}", p) && !feedback::readPage("<html>", p) && p.areas.size() >= 5, "an answer that is no page changes nothing");
    static double d = 0.5;
    auto dice = +[] { return d; };
    p.statements = {{"a", "A"}, {"b", "B"}, {"c", "C", true}};
    p.tally["a"] = {60, 2};
    const auto* s = feedback::choose(p, {}, dice);
    check(s && s->id == "b", "a statement that is clear is not asked any more, one switched off neither");
    check(!feedback::choose(p, {"b"}, dice), "one that was answered does not come again");
    p.tally["a"] = {10, 10};
    s = feedback::choose(p, {}, dice);
    check(s && s->id == "b", "the least known comes first");
  }

  ai::testHttp = []() -> std::unique_ptr<ai::Http> { return std::make_unique<FakeHttp>(); };
  TestHost host;
  host.dir = out + "/state";
  const int W = 1280, H = 800;
  auto surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(W * 2, H * 2, SkColorSpace::MakeSRGB()));
  double now = 0;
  auto app = std::make_unique<AppCore>(host, 0, false);
  auto settle = [&](double s) {
    for (double t = 0; t < s; t += 1 / 30.0) {
      now += 1 / 30.0;
      if (app->needsFrame(now)) { app->draw(surf->getCanvas(), W * 2, H * 2, 2, now); app->frameDone({2.0, -1, 1000 / 60.0}); }
    }
  };
  auto shot = [&](const std::string& name) {
    SkFILEWStream f((out + "/" + name + ".png").c_str());
    SkPixmap pm;
    if (surf->peekPixels(&pm)) SkPngEncoder::Encode(&f, pm, {});
  };
  auto until = [&](auto&& f) { for (int i = 0; i < 400 && !f(); ++i) { std::this_thread::sleep_for(std::chrono::milliseconds(5)); settle(0.05); } settle(0.1); return f(); };
  auto ptr = [&](PointerEvent::Kind k, SkPoint p, int clicks = 1) { PointerEvent e; e.kind = k; e.x = p.x(); e.y = p.y(); e.button = 0; e.clicks = clicks; app->pointer(e); settle(0.04); };
  auto click = [&](const View* v) { const SkRect r = v->winRect(); const SkPoint p{r.centerX(), r.centerY()}; ptr(PointerEvent::Move, p); ptr(PointerEvent::Down, p); ptr(PointerEvent::Up, p); settle(0.1); };
  auto key = [&](Key k, uint32_t mods = 0) { KeyEvent e; e.key = k; e.mods = mods; app->key(e); settle(0.05); };
  auto type = [&](const std::string& s) { for (char c : s) { if (c == '\n') { KeyEvent e; e.key = Key::Enter; app->key(e); } else { TextEvent e; e.utf8 = std::string(1, c); app->text(e); } } settle(0.1); };
  settle(0.2);
  check(app->newSong(""), "a song is open");
  settle(0.5);
  ui::Window& U = app->ui();
  ArrangeScreen* A = app->arrangement();
  auto& prefs = app->frame().prefs;
  auto win = [&]() -> View* { for (View* l : U.layers()) if (l->winId == "help.feedback") return l; return nullptr; };
  auto field = [&] { return static_cast<TextArea*>(U.focused()); };
  auto named = [&](const std::string& n) -> View* { return win() ? findIn(win(), [&](View* v) { return v != win() && v->describe() == n; }) : nullptr; };
  auto body = [&](size_t i) { return frame::Json::parse(asked()[i].body); };

  // ---- one press, and one can write
  View* b = A->findControl("top.feedback")->view;
  check(b->hidden(), "the button is off the top bar as it comes: Send Feedback opens from Help");
  A->hideControl("top.feedback", false);  // Show again
  settle(0.3);
  check(!b->winRect().isEmpty() && !b->hidden(), "shown again, the button stands in the top bar");
  click(b);
  settle(0.4);
  check(win() && U.focused() && U.focused()->typing(), "one press opens the window, the field is ready");
  if (!win()) return 1;
  check(win()->winRect().right() <= W && win()->winRect().left() >= 0 && win()->winRect().top() > b->winRect().bottom(), "it stands under its button");
  shot("open");
  click(named("Wish list"));
  check(host.page == feedback::server + "/wishes" && U.focused() && U.focused()->typing(), "Wish list opens the public list in the browser, the field keeps the keys");
  check(asked().empty(), "nothing goes out by opening it");
  const size_t steps = A->song()->history().undoSteps().size();
  TextArea* T = field();
  type("Loops are great");
  check(T->value() == "Loops are great", "letters go into the field, not to the song's keys");
  type("\nbut the metronome is loud");
  check(T->value() == "Loops are great\nbut the metronome is loud", "Enter starts a new line, it does not send");
  check(asked().empty(), "still nothing is sent");

  // ---- the field of several lines
  key(Key::Up);
  key(Key::Home);
  check(T->caret() == 0, "Up and Home: the first line's start");
  key(Key::Down);
  key(Key::End);
  check(T->caret() == T->value().size(), "Down and End: the last line's end");
  key(Key::Left, kShift | kAlt);
  check(T->selected() == "loud", "Shift + Alt + Left takes a word");
  type("quiet");
  check(T->value().find("is quiet") != std::string::npos, "typing replaces what is selected");
  key(Key::Z, kPrimary);
  check(T->value().find("is loud") != std::string::npos && A->song()->history().undoSteps().size() == steps, "undo takes back words, never the song");
  key(Key::Z, kPrimary | kShift);
  check(T->value().find("is quiet") != std::string::npos, "and redo");
  host.clip = "One\r\nTwo\tthree \xC3\xA9\xF0\x9F\x8E\xB5";
  key(Key::A, kPrimary);
  key(Key::V, kPrimary);
  check(T->value() == "One\nTwothree \xC3\xA9\xF0\x9F\x8E\xB5", "pasted lines stay lines");
  key(Key::Backspace);
  check(T->value() == "One\nTwothree \xC3\xA9", "Backspace takes a whole sign");
  {
    const SkRect r = T->winRect();
    ptr(PointerEvent::Down, {r.left() + 14, r.top() + 14}, 2);
    ptr(PointerEvent::Up, {r.left() + 14, r.top() + 14}, 2);
    check(T->selected() == "One", "a double-click takes the word");
  }
  { TextEvent e; e.utf8 = "ni"; e.composing = true; app->text(e); settle(0.05); TextEvent f; f.utf8 = "\xE4\xBD\xA0"; app->text(f); settle(0.05); }
  check(T->value() == "\xE4\xBD\xA0\nTwothree \xC3\xA9", "an input method's text goes in");
  key(Key::A, kPrimary);
  std::string longText;
  for (int i = 0; i < 700; ++i) longText += "word" + std::to_string(i) + (i % 40 == 39 ? "\n" : " ");
  host.clip = longText;
  key(Key::V, kPrimary);
  check(T->value().size() == 4000 && T->scrolled() > 100, "4,000 signs are the most, the field scrolls to the caret");
  shot("long");
  { ScrollEvent e; const SkRect r = T->winRect(); e.x = r.centerX(); e.y = r.centerY(); e.dy = 100000; app->scroll(e); settle(0.1); }  // dy is points now, not notches
  check(T->scrolled() < 1, "the wheel scrolls it");
  key(Key::A, kPrimary);
  type("The metronome is too loud when I record vocals.");

  // ---- the words stay when it is closed, also over a restart
  settle(1);
  key(Key::Escape);
  settle(0.4);
  check(!win(), "Escape closes it");
  check(prefs.text("feedback.draft") == "The metronome is too loud when I record vocals.", "the words are kept");
  click(b);
  settle(0.4);
  check(win() && field()->value() == "The metronome is too loud when I record vocals.", "and are there again");
  click(b);
  settle(0.4);
  check(!win(), "a second press on the button closes it");
  click(b);
  settle(0.4);
  T = field();

  // ---- a topic, no connection, too many
  click(named("Recording"));
  check(static_cast<Button*>(named("Recording"))->on() && U.focused() == T, "one click picks a topic, the field keeps the keys");
  shot("written");
  answers(0);
  key(Key::Enter, kPrimary);
  check(until([&] { return asked().size() == 1 && named("No connection. Your words are kept."); }), "no connection: it says so");
  check(T->value() == "The metronome is too loud when I record vocals.", "and keeps the words");
  shot("no-connection");
  answers(429);
  click(named("Send"));
  check(until([&] { return asked().size() == 2 && named("Too many at once. Wait a minute and send again."); }), "the server's own words are shown");

  // ---- sent
  answers(200);
  { TextField* who = static_cast<TextField*>(findIn(win(), [](View* v) { return v->describe().rfind("Email or", 0) == 0; })); click(who); type("a@b.c"); }
  click(named("Send"));
  check(until([&] { return named("Thank you. It arrived.") != nullptr && asked().size() == 4; }), "Send: thank you");
  settle(0.3);
  shot("thanks");
  host.page.clear();
  click(named("Wish list"));
  check(host.page == feedback::server + "/wishes", "and from the thank-you too");
  {
    const auto j = body(2);
    check(asked()[2].method == "POST" && asked()[2].url == feedback::server + "/api/answers", "it goes to the feedback page's server");
    check(j.get("text") == "The metronome is too loud when I record vocals." && j.get("area") == "record" && j.get("contact") == "a@b.c" && j.get("src") == "app", "the words, the topic, the contact, and that it came from the app");
    check(j.get("ver") == FN_DAW_VERSION && j.get("os").rfind("macOS 15.2, ", 0) == 0 && j.get("os").size() <= 60, "with version and system");
    check(j.o.size() == 6, "and nothing else");
    check(asked()[3].method == "GET", "only then the newest questions are read");
  }
  check(prefs.text("feedback.draft").empty(), "the sent words are not kept");

  // ---- one statement, one click
  check(named("Agree") && named("Disagree"), "a statement to agree with");
  click(named("Agree"));
  check(until([&] { return asked().size() == 5; }), "one click sends it");
  check(body(4).find("votes") && body(4).find("votes")->o.size() == 1 && body(4).find("votes")->o[0].second.str() == "y" && !body(4).find("text"), "the vote alone");
  check(until([&] { return named("A new statement.") != nullptr; }), "the next one is from the newest questions");
  click(named("Disagree"));
  check(until([&] { return !named("Agree"); }), "none left: the question goes");
  check(prefs.text("feedback.answered").find("n1") != std::string::npos, "what was answered is remembered");

  // ---- taken back
  click(named("Take it back"));
  check(until([&] { return named("Taken back. Nothing of it is kept.") != nullptr; }), "it can be taken back");
  check(asked().back().method == "DELETE" && asked().back().url == feedback::server + "/api/answers/11111111-2222-3333-4444-555555555555", "that one answer");
  click(named("Write another"));
  settle(0.3);
  check(U.focused() && U.focused()->typing() && named("New topic"), "another one, with the newest topics");

  // ---- without version and system
  View* tick = findIn(win(), [](View* v) { return v->describe().rfind("Fortuan ", 0) == 0; });
  check(tick != nullptr, "version and system are shown before they are sent");
  if (tick) click(tick->parent());
  type("Second");
  size_t n = asked().size();
  key(Key::Enter, kPrimary);
  check(until([&] { return asked().size() >= n + 1 && named("Thank you. It arrived."); }), "Cmd or Ctrl + Enter sends");
  check(!body(n).find("ver") && !body(n).find("os") && !body(n).find("area"), "without the tick neither goes along");
  key(Key::Escape);
  settle(0.3);

  // ---- what is open picks the topic; the other ways in
  A->toggleMixer();
  settle(0.5);
  feedback::Page built = feedback::builtInPage();
  prefs.reset("feedback.page");
  app->frame().cmds.run("help.report");
  settle(0.4);
  check(win() != nullptr, "Report a problem opens the same window");
  type("The fader sticks");
  n = asked().size();
  key(Key::Enter, kPrimary);
  check(until([&] { return asked().size() >= n + 1 && named("Thank you. It arrived."); }) && body(n).get("area") == "mixer", "with the Mixer open it is about the Mixer");
  key(Key::Escape);
  A->toggleMixer();
  settle(0.5);
  app->frame().cmds.run("assistant.report");
  settle(0.4);
  check(win() && field()->describe() == "Which answer was wrong, and why?", "an answer of the assistant has its own question");
  type("Wrong key");
  n = asked().size();
  key(Key::Enter, kPrimary);
  key(Key::Escape);  // closed while it is on its way
  check(until([&] { return asked().size() >= n + 1; }) && body(n).get("src") == "app-assistant", "and its own mark");
  settle(0.5);
  check(!win(), "closed while it is on its way: it stays closed");

  // ---- a screenshot: press, draw a box, it stands in the window and goes with the words
  auto layer = [&](const std::string& name) -> View* { for (View* l : U.layers()) if (l->describe() == name) return l; return nullptr; };
  click(b);
  settle(0.4);
  type("This part");
  click(named("Screenshot"));
  settle(0.4);
  check(!win() && layer("Screenshot"), "Screenshot: the window steps aside");
  ptr(PointerEvent::Move, {300, 200});
  ptr(PointerEvent::Down, {300, 200});
  ptr(PointerEvent::Move, {500, 260});
  ptr(PointerEvent::Move, {700, 420});
  settle(0.1);
  shot("screenshot-box");
  ptr(PointerEvent::Up, {700, 420});
  settle(0.3);
  auto inPick = [&](const std::string& t) -> View* { View* l = layer("Screenshot"); return l ? findIn(l, [&](View* v) { return v != l && v->describe() == t; }) : nullptr; };
  check(layer("Screenshot") && !win() && inPick("Take screenshot"), "the box stays, to be changed; nothing is taken yet");
  auto drag = [&](SkPoint a, SkPoint z) { ptr(PointerEvent::Move, a); ptr(PointerEvent::Down, a); ptr(PointerEvent::Move, z); ptr(PointerEvent::Up, z); settle(0.1); };
  drag({700, 420}, {640, 380});  // the corner handle
  drag({300, 290}, {340, 290});  // the left side
  drag({500, 250}, {560, 270});  // inside: it moves, to 400..700 x 220..400
  shot("screenshot-handles");
  if (!inPick("Take screenshot")) return 1;
  click(inPick("Take screenshot"));
  settle(0.4);
  check(win() && !layer("Screenshot") && named("Screenshot picture") && field()->value() == "This part", "the box is drawn: the window is back with the picture and the words");
  shot("screenshot-taken");
  n = asked().size();
  key(Key::Enter, kPrimary);
  check(until([&] { return asked().size() >= n + 2 && named("Thank you. It arrived."); }), "words and picture are sent");
  if (asked().size() >= n + 2) {
    const auto r = asked()[n + 1];
    check(body(n).get("text") == "This part" && r.method == "PUT" && r.url == feedback::server + "/api/answers/11111111-2222-3333-4444-555555555555/picture", "the picture goes to its answer");
    const auto codec = SkJpegDecoder::Decode(SkData::MakeWithCopy(r.body.data(), r.body.size()), nullptr);
    check(codec && codec->dimensions() == SkISize::Make(600, 360), "it is a JPEG of the box as it was left, as sharp as the screen");
    if (codec) {
      const SkImageInfo ii = SkImageInfo::MakeN32Premul(600, 360);
      SkBitmap got;
      got.allocPixels(ii);
      codec->getPixels(ii, got.getPixels(), got.rowBytes());
      SkPixmap pm;
      surf->peekPixels(&pm);
      int far_ = 0;
      for (int y = 20; y < 360; y += 40) for (int x = 20; x < 600; x += 40) {
        const SkColor p = got.getColor(x, y), q = pm.getColor(800 + x, 440 + y);
        if (std::abs((int)SkColorGetG(p) - (int)SkColorGetG(q)) > 24) ++far_;
      }
      check(far_ <= 8, "it shows what was there, not dimmed (" + std::to_string(far_) + " of 135 points differ)");
    }
    check(r.headers.back().second == "image/jpeg", "and says so");
  }
  key(Key::Escape);
  settle(0.3);
  click(b);
  settle(0.4);
  check(!named("Screenshot picture"), "it is gone after sending");
  click(named("Screenshot"));
  settle(0.4);
  key(Key::Escape);
  settle(0.3);
  check(win() && !named("Screenshot picture"), "Escape takes no picture");
  click(named("Screenshot"));
  settle(0.4);
  click(layer("Screenshot"));  // no drag: no box
  settle(0.3);
  check(layer("Screenshot") != nullptr, "a click alone takes nothing");
  key(Key::Enter);
  settle(0.3);
  check(named("Screenshot picture") != nullptr, "without a box, Enter takes the whole window");
  n = asked().size();
  key(Key::Enter, kPrimary);
  check(until([&] { return asked().size() >= n + 2; }) && body(n).get("text") == "Screenshot" && asked()[n + 1].body.size() < 500000, "a picture alone can be sent, and it is not too big");
  until([&] { return named("Thank you. It arrived.") != nullptr; });
  key(Key::Escape);
  settle(0.3);
  click(b);
  settle(0.3);
  click(named("Screenshot"));
  settle(0.4);
  key(Key::Enter);
  settle(0.3);
  click(named("Remove"));
  settle(0.3);
  check(win() && !named("Screenshot picture") && named("Screenshot"), "Remove takes it out again");
  key(Key::Escape);
  settle(0.3);

  // ---- ten topics with short names, and one's own
  prefs.reset("feedback.page");
  click(b);
  settle(0.4);
  click(named("+"));
  settle(0.3);
  check(win() && U.focused() && U.focused()->typing(), "the plus opens a field, ready to be written in");
  type("Drums\n");
  settle(0.3);
  check(named("Drums") != nullptr && field()->describe() != "", "the new topic is a button of its own");
  shot("own-topic");
  type("Own words");
  n = asked().size();
  key(Key::Enter, kPrimary);
  check(until([&] { return asked().size() >= n + 1 && named("Thank you. It arrived."); }) && body(n).get("area") == "own:Drums", "it goes with the words");
  key(Key::Escape);
  settle(0.3);
  click(b);
  settle(0.4);
  check(named("Drums") != nullptr, "and is there next time");
  key(Key::Escape);
  settle(0.3);

  // ---- the start after a crash
  auto crashed = [&] {
    auto r = std::make_unique<crash::Report>();
    r->kind = "crash"; r->what = "SIGSEGV at 0x0"; r->thread = "main"; r->ver = "1.868"; r->build = "1000"; r->plat = "mac-arm64";
    r->os = "macOS 15.2, arm64"; r->gpu = "Metal, Apple M4"; r->now = "12 tracks, playing, Mixer open"; r->up = 1260;
    r->stack = {"Fortuan+0x1a2b", "Fortuan+0x3c4d", "AppKit+0x99"};
    r->trail = {"-14.2s play", "-9.1s command mixer.toggle", "-3.0s edit: Volume *", "-0.4s command edit.undo"};
    crash::setLast(std::move(r));
  };
  int gone = -9;
  auto ask = [&] { gone = -9; return app->frame().askCrash("Start normally, or in safe mode: default look, no plug-ins.", [&](int i) { gone = i; }); };
  const std::string unsent = host.dir + "/crash-unsent.json";
  check(!ask(), "no report: the plain question comes");
  crashed();
  check(ask() && !crash::last(), "a report: its own window");
  settle(0.4);
  View* cw = layer("Crash report");
  check(cw != nullptr, "it is open");
  if (!cw) return 1;
  auto in = [&](const std::string& t) { return findIn(cw, [&](View* v) { return v != cw && v->describe() == t; }); };
  shot("crash-window");
  auto ticked = [&](const std::string& words) { return findIn(cw, [&](View* v) { return v->describe() == words; })->parent()->children()[0].get(); };
  check(prefs.text("crash.reports") == "ask" && in("Send report") && in("Send report")->winRect().width() > 380, "it asks, with one large button");
  click(in("Show report"));
  settle(0.3);
  shot("crash-window-report");
  check(asked().size() >= n, "nothing is sent yet");
  click(in("You can leave this empty"));
  type("I undid a fader");
  n = asked().size();
  click(in("Send report"));
  check(until([&] { return asked().size() > n; }) && gone == 1 && !layer("Crash report"), "one press goes on and sends it");
  check(asked()[n].url == feedback::server + "/api/crashes" && body(n).get("note") == "I undid a fader" && body(n).get("what") == "SIGSEGV at 0x0" && body(n).find("trail")->a.size() == 4 && body(n).getNum("up") == 1260, "with the last steps and the words");
  check(until([&] { return !fs::exists(unsent); }), "sent: nothing waits");
  crashed();
  ask();
  settle(0.3);
  cw = layer("Crash report");
  answers(0);
  n = asked().size();
  click(ticked("Start in safe mode"));
  click(in("Send report"));
  check(until([&] { return asked().size() > n; }) && gone == 0 && fs::exists(unsent), "no connection: it waits");
  settle(0.5);
  answers(200);
  n = asked().size();
  app->frame().sendWaiting();
  check(until([&] { return asked().size() > n && !fs::exists(unsent); }) && body(n).get("kind") == "crash", "and goes at the next start");
  crashed();
  ask();
  settle(0.3);
  cw = layer("Crash report");
  n = asked().size();
  click(in("Don't send"));
  settle(0.5);
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  settle(0.2);
  check(asked().size() == n && !fs::exists(unsent) && prefs.text("crash.reports") == "ask" && gone == 1, "Don't send: nothing goes, and the next crash asks again");
  crashed();
  ask();
  settle(0.3);
  cw = layer("Crash report");
  n = asked().size();
  click(ticked("Always send these"));
  click(in("Send report"));
  check(until([&] { return asked().size() > n; }) && prefs.text("crash.reports") == "always", "Always send these is kept");
  settle(0.3);
  crashed();
  n = asked().size();
  check(!ask() && !crash::last() && until([&] { return asked().size() > n; }) && body(n).get("kind") == "crash", "Always: the next one goes without a question");
  settle(0.3);
  prefs.set("crash.reports", frame::Json(std::string("never")));
  crashed();
  n = asked().size();
  check(!ask() && !crash::last(), "Never: no question");
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  settle(0.3);
  check(asked().size() == n && !fs::exists(unsent), "and nothing goes");
  prefs.reset("crash.reports");
  // ---- sound gaps and slow pictures: collected without a word, and sent together only if the person wants it
  {
    auto later = [&] { settle(0.3); now += 1.2; app->draw(surf->getCanvas(), W * 2, H * 2, 2, now, true); feedback::troubleFrame(*app, 1); settle(0.3); };  // (an idle window draws nothing)
    auto slow = [&](int n) { for (int i = 0; i < n; ++i) feedback::troubleFrame(*app, 80); later(); };
    auto any = [&](const std::string& n) -> View* { for (View* l : U.layers()) if (View* v = findIn(l, [&](View* x) { return x->describe() == n; })) return v; return nullptr; };
    double clock = 1e9;
    const auto was = feedback::wallClock;
    feedback::wallClock = [&] { return clock; };
    feedback::installTrouble(*app);
    later();
    n = asked().size();
    slow(20);
    check(feedback::foundLine(*app) == "Nothing collected", "a few slow pictures are no trouble");
    const size_t layers = U.layers().size();
    slow(80);
    check(feedback::foundLine(*app).rfind("1 collected", 0) == 0 && U.layers().size() == layers && !any("Never") && asked().size() == n, "many: collected, nothing asks, nothing is sent");
    check(!prefs.flag("trouble.auto"), "automatic sending is off until ticked");
    clock += 7200;
    feedback::installTrouble(*app);  // kept for the next start
    slow(70);
    clock += 10 * 86400;
    later();
    check(feedback::foundLine(*app).rfind("2 collected", 0) == 0 && asked().size() == n, "without the tick nothing ever goes by itself");
    app->frame().cmds.run("view.performance");
    settle(0.4);
    View* tw = layer("Performance test");
    check(any("Run test") && any("Send now") && any("Show"), "one window: the test and the collected reports");
    shot("performance-test");
    const SkRect send = any("Send now") ? any("Send now")->winRect() : SkRect::MakeEmpty();
    if (View* v = any("Show")) click(v);
    settle(0.4);
    shot("performance-collected");
    check(feedback::foundText(*app).find("2 times:") != std::string::npos, "all that would be sent can be read, as one report");
    if (View* v = any("Send now")) click(v);
    check(until([&] { return asked().size() > n; }) && body(n).get("kind") == "slow" && body(n).get("what").find("2 times: ") == 0, "Send now sends one report for all: " + (asked().size() > n ? body(n).get("what") : ""));
    settle(1.5);
    check(feedback::foundLine(*app) == "Nothing collected", "and what went is no longer collected");
    check(any("Send now") && !any("Send now")->enabled() && any("Send now")->winRect() == send, "Send now stays in its place, grey");
    (void)tw;
    for (View* l : U.layers()) U.closeLayer(l);
    prefs.set("trouble.auto", frame::Json(true));
    feedback::installTrouble(*app);
    later();
    n = asked().size();
    slow(80);
    clock += 1800;
    feedback::installTrouble(*app);
    later();
    check(asked().size() == n, "not within 3 days of the last, nor right after trouble");
    clock += 3 * 86400;
    feedback::installTrouble(*app);
    later();
    check(until([&] { return asked().size() > n; }), "ticked: it goes by itself when it is due");
    settle(0.5);
    prefs.set("trouble.auto", frame::Json(false));
    prefs.define("trouble.reports", frame::Json(std::string("ask")));
    prefs.set("trouble.reports", frame::Json(std::string("always")));
    feedback::installTrouble(*app);
    check(prefs.flag("trouble.auto"), "who had chosen Always stays on");
    prefs.set("trouble.auto", frame::Json(false));
    feedback::wallClock = was;
    std::vector<std::string> sent = {"aaaaaaaaaaaa", "bbbbbbbbbbbb", "cccccccccccc"};
    const auto said = feedback::fixedFor("# x\naaaaaaaaaaaa 1.872 closing the Mixer\r\nbbbbbbbbbbbb 1.872 closing the Mixer\nnothing\n", sent);
    check(said == std::vector<std::string>{"Fixed in 1.872: closing the Mixer"} && sent == std::vector<std::string>{"cccccccccccc"}, "a repaired crash is said once to who reported it");
  }
#ifndef _WIN32  // the use log is not built for Windows (crash/use_log.cpp)
  {  // ---- the use log: off until it is switched on, then what is done here stands in it
    const std::string dir = feedback::useFolder(*app);
    check(!use::on() && !fs::exists(dir), "the use log is off");
    prefs.set("developer.useLog", frame::Json(true));
    check(use::on(), "and on at once");
    app->ui().notify("Could not save the song", 3);
    click(b);
    settle(0.4);
    if (View* t = findIn(win(), [](View* v) { return v->typing(); })) click(t);
    for (Key k : {Key::S, Key::E}) key(k);
    type("my secret words");
    app->key({true, false, Key::Escape, 0});
    app->frame().cmds.run("transport.metronome");
    app->pointer({PointerEvent::Down, 600, 400});
    app->pointer({PointerEvent::Move, 650, 430});
    app->pointer({PointerEvent::Up, 650, 430});
    prefs.set("developer.useLog", frame::Json(false));
    check(!use::on(), "off again at once");
    std::string s;
    for (auto& e : fs::directory_iterator(dir)) { std::ifstream f(e.path(), std::ios::binary); s.append((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); }
    for (const char* w : {" start Fortuan ", " state ", " says 3 Could not save", " press left ", " do command transport.metronome", " type keys x2", " drag 600,400 to 650,430", " end closed"}) check(s.find(w) != std::string::npos, std::string("in the use log:") + w);
    check(s.find("secret") == std::string::npos, "never what is typed");
    std::ofstream(dir + "/on") << "";
    feedback::installUse(*app);
    check(use::on() && prefs.flag("developer.useLog") && !fs::exists(dir + "/on"), "a file named on switches it on, once");
    prefs.set("developer.useLog", frame::Json(false));
    std::printf("%s\n", s.substr(std::min<size_t>(s.size(), 64)).c_str());
  }
#endif
  prefs.set("look.theme", frame::Json(std::string("light")));
  click(b);
  settle(0.5);
  shot("light");
  {  // ---- a search of the ? menu that had no tutorial: the words and the version, nothing else
    answers(200);
    const size_t at = asked().size();
    bool done = false, ok = false;
    feedback::sendSearch(*app, "granular freeze", false, [&](bool w) { done = true; ok = w; });
    check(until([&] { return done; }) && ok && asked().size() == at + 1, "a search is sent");
    if (asked().size() == at + 1) {
      const auto b = body(at);
      check(b.get("text") == "Nothing found for: granular freeze" && b.get("src") == "search" && b.get("area") == "own:Search" && !b.get("ver").empty() && b.get("os").empty() && b.get("contact").empty(),
            "with the words and the version only");
    }
  }
  {  // ---- what Fortuan learned from playing: counts only, shared when the person says so
    share::Listener in;
    // 120 bpm: a sixteenth is 125 ms; every note 10 ms behind the beat
    for (int i = 0; i < 40; ++i) {
      const double beat = i * 0.5 + 0.02, t = i * 0.25;
      in.note("Secret Track", 60 + (i % 2) * 2, 100 / 127.0f, true, beat, 120, t);
      in.note("Secret Track", 60 + (i % 2) * 2, 0, false, beat, 120, t + 0.1);
    }
    const share::Learned& l = in.learned;
    check(l.notes == 40 && l.step[0] == 5 && l.late[0] == 50 && l.loud[0] == 500 && l.len[1] == 40 && l.move[14] == 20 && l.move[10] == 19,
          "played notes are added up: beat, loudness, length, step to the next");
    check(share::inWords(l).find("about 10 ms behind the beat") != std::string::npos, "said in words");
    const std::string sent = share::bodyOf(l);
    check(sent.find("Secret") == std::string::npos && sent.find("\"notes\":40") != std::string::npos && share::Learned::read(frame::Json::parse(sent)).json().dump() == l.json().dump(),
          "what is sent has the counts and no names");

    answers(200);
    share::Listener& mine = share::listener(*app);
    mine.forget();
    mine.learned = l;
    size_t at = asked().size();
    check(!share::send(*app) && asked().size() == at, "too little is never sent");
    mine.learned.notes = 60;
    check(share::send(*app) && until([&] { return asked().size() == at + 1; }), "Share sends it");
    check(asked().back().url == feedback::server + "/api/lessons" && until([&] { settle(0.1); return mine.learned.notes == 0; }), "to the server, and it starts again");
    settle(0.5);
    answers(0);
    mine.learned = l;
    mine.learned.notes = 60;
    at = asked().size();
    check(share::send(*app) && until([&] { return asked().size() == at + 1; }), "with no connection it is tried");
    mine.learned.notes += 5;
    check(until([&] { settle(0.1); return mine.learned.notes == 65; }) && mine.learned.step[0] == 5, "and kept, with what was played meanwhile");
    answers(200);

    // nothing by itself: asked quietly, under the bell
    mine.forget();
    mine.learned = l;
    mine.learned.notes = share::kAsk;
    app->frame().prefs.set("share.asked", frame::Json(0.0));
    at = asked().size();
    settle(2.5);
    const auto& h = app->frame().notices.history();
    check(asked().size() == at && !h.empty() && h.front().go && !h.front().shown, "enough for a question: a line under the bell, no card, nothing sent");
    share::open(*app);
    settle(0.5);
    shot("learned");
  }
  {
    const size_t at = asked().size();
    const auto day = std::chrono::system_clock::time_point(std::chrono::hours(24 * 21000));
    reportDailyRun(*app, day);
    app->ai()->jobs.wait();
    check(asked().size() == at, "anonymous daily count starts off");
    prefs.set("general.dailyRunCount", frame::Json(true));
    reportDailyRun(*app, day);
    reportDailyRun(*app, day);
    app->ai()->jobs.wait();
    const auto requests = asked();
    check(requests.size() == at + 1, "two starts on the same UTC day send once");
    if (requests.size() > at) {
      const auto& request = requests[at];
      check(request.url == "https://login.fortuan421.com/api/daily-run" && request.method == "POST"
                && request.body == "1" && !request.allowCookies
                && request.headers == decltype(request.headers){{"Content-Type", "text/plain"}, {"User-Agent", "Fortuan Native"}},
            "daily count sends only its flag, with no account or computer ID");
    }
    reportDailyRun(*app, day + std::chrono::hours(24));
    app->ai()->jobs.wait();
    check(asked().size() == at + 2, "first start on a new UTC day sends another flag");
  }
  app->frame().shutdown();
  app.reset();
  ai::testHttp = nullptr;
  std::printf("%d failed\n", gFails);
  return gFails ? 1 : 0;
}
