// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: when the sound had gaps or the pictures came too late, Fortuan writes it down and keeps quiet (Ilja,
// 2 Jan 2027: "consolidate all the reports and then have it sent", not once a week but more often, not right after something
// went wrong, and "the user should be able to turn on automatic reports being sent with a tick box"). Nothing leaves the
// computer unless that box is ticked or "Send now" is pressed in the Performance test window. It also says when a crash
// this computer reported is fixed. No timer: it counts after each drawn picture.
#include <algorithm>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <sstream>

#include "arrange/arrange.h"
#include "core/app_core.h"
#include "core/ui/resources.h"
#include "crash/crash.h"
#include "feedback/feedback.h"
#include "fn_version.h"
#include "frame/frame.h"

namespace fn::feedback {
namespace {
using namespace fn::ui;

constexpr double kSpan = 300;     // seconds looked at together
constexpr int kGaps = 8;          // sound gaps in that time
constexpr int kSlow = 60;         // pictures that took more than kLate ms: opening a song costs a few, that is no trouble
constexpr double kLate = 50;
constexpr double kDay = 86400;
constexpr double kEvery = 3 * kDay;  // automatic sending: at most this often
constexpr double kCalm = 3600;       // and never sooner than this after the last trouble
constexpr size_t kKeep = 12;         // the oldest go first

struct Watch {
  double from = -1, look = 0;
  long long gaps0 = -1;
  int slow = 0;
};
Watch gW;

struct Found {
  double at = 0;
  bool gaps = false;  // sound gaps, else slow pictures
  int n = 0;
  std::string what, body;
};
std::vector<Found> gFound;
double gSent = 0, gNextTry = 0;
bool gSending = false;

std::filesystem::path file(AppCore& app) {
  const std::string p = app.ui().host().settingsDir() + "/performance-reports.json";
  return std::filesystem::path(std::u8string(p.begin(), p.end()));
}

void save(AppCore& app) {
  frame::Json all = frame::Json::object(), l = frame::Json::array();
  for (auto& f : gFound) {
    frame::Json j = frame::Json::object();
    j.set("at", f.at).set("gaps", f.gaps).set("n", f.n).set("what", f.what).set("body", f.body);
    l.push(std::move(j));
  }
  all.set("sent", gSent);
  all.set("found", std::move(l));
  std::ofstream(file(app), std::ios::binary | std::ios::trunc) << all.dump();
}

std::vector<frame::Json> list(const frame::Json& j, const char* key) {
  const frame::Json* l = j.find(key);
  return l ? l->a : std::vector<frame::Json>{};
}

void load(AppCore& app) {
  gFound.clear();
  gSent = gNextTry = 0;
  gSending = false;
  std::ifstream in(file(app), std::ios::binary);
  const std::string s((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (s.empty()) return;
  const frame::Json all = frame::Json::parse(s);
  gSent = all.getNum("sent");
  for (auto& j : list(all, "found")) {
    const frame::Json* gaps = j.find("gaps");
    gFound.push_back({j.getNum("at"), gaps && gaps->boolean(), (int)j.getNum("n"), j.get("what"), j.get("body")});
  }
}

// Everything collected as one report: the newest in full, one line for each earlier one before its last steps
std::string together() {
  if (gFound.empty()) return "";
  const Found& last = gFound.back();
  if (gFound.size() == 1) return last.body;
  frame::Json j = frame::Json::parse(last.body);
  long long gaps = 0, slow = 0;
  frame::Json trail = frame::Json::array();
  for (auto& f : gFound) {
    (f.gaps ? gaps : slow) += f.n;
    if (&f == &last) continue;
    const frame::Json old = frame::Json::parse(f.body);
    const long hours = std::lround((last.at - f.at) / 3600);
    trail.push(frame::Json((std::to_string(hours) + " h earlier: " + f.what + (old.get("ver").empty() ? "" : ", " + old.get("ver")) + ", " + old.get("now")).substr(0, 100)));
  }
  for (auto& x : list(j, "trail"))
    if (trail.a.size() < 80) trail.push(x);
  std::string what = std::to_string(gFound.size()) + " times:";
  if (gaps) what += " " + std::to_string(gaps) + " sound gaps";
  if (slow) what += std::string(gaps ? "," : "") + " " + std::to_string(slow) + " slow pictures";
  j.set("kind", gaps ? "late" : "slow").set("what", what);
  j.set("trail", std::move(trail));
  return j.dump();
}

void record(AppCore& app, bool gaps, int n, const std::string& what) {
  gFound.push_back({wallClock(), gaps, n, what, crash::bodyOf(crash::soFar(gaps ? "late" : "slow", what), "")});
  while (gFound.size() > kKeep) gFound.erase(gFound.begin());
  save(app);
}

void sendWhenDue(AppCore& app) {
  if (gSending || gFound.empty() || !app.frame().prefs.flag("trouble.auto")) return;
  const double now = wallClock();
  if (now < gNextTry || now - gSent < kEvery || now - gFound.back().at < kCalm) return;
  sendFound(app, false);
}
}  // namespace

std::function<double()> wallClock = [] { return (double)std::time(nullptr); };

std::string foundLine(AppCore&) {
  return gFound.empty() ? "Nothing collected" : std::to_string(gFound.size()) + " collected, the last: " + gFound.back().what;
}

std::string foundText(AppCore&) {
  const std::string body = together();
  if (body.empty()) return "";
  const frame::Json j = frame::Json::parse(body);
  std::string t = "All that is sent:\n\n";
  for (const char* k : {"what", "ver", "build", "plat", "os", "gpu", "now"})
    if (const std::string v = j.get(k); !v.empty()) t += v + "\n";
  t += "\nLast steps, in seconds before:\n";
  for (auto& x : list(j, "trail")) t += x.str() + "\n";
  return t;
}

void sendFound(AppCore& app, bool byHand) {
  const std::string body = together();
  if (body.empty() || gSending || !app.ai() || !app.ai()->http) return;
  gSending = true;
  const double upTo = gFound.back().at;
  AppCore* a = &app;
  send(app, body, "", [a, upTo, byHand](int status) {
    gSending = false;
    const bool sent = status / 100 == 2;
    if (!sent) gNextTry = wallClock() + kCalm;
    if (sent || status == 400 || status == 413) {  // one that is refused is not sent for ever
      std::erase_if(gFound, [upTo](const Found& f) { return f.at <= upTo; });
      gSent = wallClock();
      save(*a);
    }
    if (byHand) a->frame().notices.post(sent ? "Report sent. Thank you" : "Report not sent. It stays collected", sent ? 1 : 2, frame::Notices::Loud);
    else if (sent) a->frame().notices.post("Performance report sent", 0, frame::Notices::Quiet);
  }, false);
}

void installTrouble(AppCore& app) {
  gW = Watch{};
  auto& prefs = app.frame().prefs;
  prefs.define("trouble.reports", frame::Json(std::string("ask")));  // until 1.878: ask, always, never
  if (prefs.text("trouble.reports") == "always") prefs.set("trouble.auto", frame::Json(true));  // they had said yes already
  prefs.reset("trouble.reports");
  prefs.define("reports.sent", frame::Json::array());
  load(app);
}

void troubleFrame(AppCore& app, double cpuMs) {
  if (cpuMs > kLate) ++gW.slow;
  const double now = app.ui().now();
  if (now < gW.look) return;
  gW.look = now + 1;
  ArrangeScreen* A = app.arrangement();
  if (A && A->playing()) return;  // nothing is written or sent while something plays
  sendWhenDue(app);
  if (!A || !A->song()) return;
  const long long gaps = A->engine().dropouts();
  if (gW.from < 0 || now - gW.from > kSpan || gaps < gW.gaps0) { gW.from = now; gW.gaps0 = gaps; gW.slow = 0; }  // (the count starts again with a new output)
  const long long g = gaps - gW.gaps0;
  if (g < kGaps && gW.slow < kSlow) return;
  const int min = std::max(1, (int)std::lround((now - gW.from) / 60));
  const int n = g >= kGaps ? (int)g : gW.slow;
  record(app, g >= kGaps, n, std::to_string(n) + (g >= kGaps ? " sound gaps" : " slow pictures") + " in " + std::to_string(min) + " min");
  gW = Watch{};
  gW.look = now + 600;
}

std::vector<std::string> fixedFor(const std::string& list, std::vector<std::string>& sent) {
  std::vector<std::string> out;
  std::istringstream in(list);
  for (std::string l; std::getline(in, l);) {
    if (!l.empty() && l.back() == '\r') l.pop_back();
    std::istringstream w(l);
    std::string mark, ver, text;
    if (l.empty() || l[0] == '#' || !(w >> mark >> ver) || !std::getline(w >> std::ws, text)) continue;
    const auto at = std::find(sent.begin(), sent.end(), mark);
    if (at == sent.end()) continue;
    sent.erase(at);
    const std::string say = "Fixed in " + ver + ": " + text;
    if (std::find(out.begin(), out.end(), say) == out.end()) out.push_back(say);
  }
  return out;
}

void sayFixed(AppCore& app) {
  const frame::Json l = app.frame().prefs.get("reports.sent");
  const res::Blob* b = res::find("feedback/fixed-reports.txt");
  if (!b || l.type != frame::Json::Arr || l.a.empty()) return;
  std::vector<std::string> sent;
  for (auto& x : l.a) sent.push_back(x.str());
  const size_t n = sent.size();
  for (const std::string& t : fixedFor(std::string((const char*)b->data, b->size), sent)) app.frame().notices.post(t + ". You reported it, thank you", 1, frame::Notices::Loud);
  if (sent.size() == n) return;
  frame::Json rest = frame::Json::array();
  for (auto& s : sent) rest.push(frame::Json(s));
  app.frame().prefs.set("reports.sent", rest);
}

}  // namespace fn::feedback
