// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "core/lang.h"
#include "frame/frame.h"
#include "crash/crash.h"
#include "frame/settings_keys.h"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>

#include "core/ui/theme_maker.h"
#include "frame/splash.h"
#include "frame/settings_theme.h"
#include "frame/scale_lab.h"
#include "frame/settings_tools.h"
#include "frame/update_install.h"
#include "yoga/Yoga.h"

namespace fn::frame {
using namespace ui;

namespace {
double unixNow() { return (double)std::time(nullptr); }
}  // namespace

// a zero-size child of the window root: receives the frame clock's wakes and ticks for the frame services
class ClockView : public View {
 public:
  explicit ClockView(AppFrame& f) : fF(f) {
    YGNodeStyleSetPositionType(node(), YGPositionTypeAbsolute);
    width(0).height(0);
  }
  bool hitSelf(SkPoint) const override { return false; }
  void wake(double now) override {
    if (std::exchange(fSave, false)) fF.prefs.save();
    fF.updateStep(now);
  }
  bool tick(double now) override {
    bool more = fF.fBench.tick(now);
    more |= fF.hueStep(now);
    return more;
  }
  void saveSoon() { fSave = true; wakeAt(now() + 0.5); }

 private:
  bool fSave = false;
  AppFrame& fF;
};

AppFrame::AppFrame(Host& host, Window& win, FrameInfo i)
    : prefs(host.settingsDir()),
      guard(host.settingsDir()),
      notices(win, prefs),
      screens(host, win, prefs, notices),
      updater(i.product.empty() ? i.version : i.product, i.platform, host.settingsDir(), {}),
      timeMachine(host.settingsDir() + "/timemachine", 50),
      info(std::move(i)),
      fHost(host),
      fWin(win),
      fBench(win, perf) {
  defineSettings(prefs);
  setArtVersion(info.product.empty() ? info.version : info.product, info.release);  // task SPN
  Screens::define(prefs);
  prefs.define("updates.later", Json(""));   // the version the user said Later to, and when
  prefs.define("updates.laterAt", Json(0));
  prefs.define("updates.windowHeight", Json(0));
  prefs.define("updates.olderStayed", Json(""));  // the older copies of the app that could not go to the Trash
  prefs.define("updates.refused", Json(""));  // a version that could not be put in place: Automatic updates leaves it to a click
  prefs.define("updates.checked", Json(0));  // when the update page last answered
  prefs.define("live.splitStyles", Json(false));  // layers go to a track for each play style (files/play_style.h)
  prefs.define("live.recordTo", Json("auto"));  // what Record does while Live is on: auto, song or part (files/live_rec.h)
  prefs.define("updates.skip", Json(""));    // the version the user went back from: not offered by itself any more
  prefs.define("look.ownThemes", Json::array());  // the saved themes of Settings > Look > Theme
  prefs.define("window.w", Json(0));
  prefs.define("window.h", Json(0));
  registerCommands();
  settingsKeys() = {&cmds, &fHost};
}

std::filesystem::path AppFrame::safeNextFile() const {
  const std::string d = fHost.settingsDir() + "/safe-next";
  return std::filesystem::path(std::u8string(d.begin(), d.end()));
}

AppFrame::~AppFrame() {
  shutdown();
  if (settingsKeys().cmds == &cmds) settingsKeys() = {};
}

// What older versions saved for the look, carried over once: the default was called "flat" before 1.853, the theme "ilja" was
// there from 1.853 to 1.857 (a setting that names it goes back to its own default), and the background
// sliders are the theme's own Brightness and Warmth now.
static void carryOldLook(Prefs& p) {
  if (p.text("look.theme") == "flat") p.reset("look.theme");
  for (const char* id : {"look.theme", "look.dayTheme", "look.nightTheme"}) if (p.text(id) == "ilja") p.reset(id);
  const bool shade = !p.isDefault("look.bright") || !p.isDefault("look.tint") || !p.isDefault("look.tintHue");
  if (!shade) return;
  ThemeCode c = themeCodeOf(p.text("look.theme"));
  const bool light = c.light();
  auto had = [&](const char* id, double def) { return p.isDefault(id) ? def : p.number(id); };
  const double by = had("look.bright", 35) - 35, tint = had("look.tint", 25), hue = had("look.tintHue", 215);
  if (by) c.b = std::clamp((int)std::lround(c.b + by * (by > 0 ? 0.5 : 0.6)), light ? 55 : 0, light ? 100 : 54);
  if (tint != 25 || hue != 215) c.w = (int)std::lround(tint) * (hue < 110 || hue > 300 ? 1 : -1);
  for (const char* id : {"look.bright", "look.tint", "look.tintHue"}) p.reset(id);
  if (c != themeCodeOf(p.text("look.theme"))) p.set("look.theme", Json(printThemeCode(c)));
}

void AppFrame::begin() {
  fCrashed = guard.start();
  fSafe = guard.safeModeAdvised();
  std::error_code ec;
  if (std::filesystem::remove(safeNextFile(), ec)) fSafe = true;  // the last run asked for it
  prefs.load();
  if (lang::set(prefs.text("look.language"))) fWin.wordsChanged();
  carryOldLook(prefs);
  offerThemes();
  bool found = false;
  session = loadSession(host().settingsDir(), &found);
  fNewcomer = !found && !prefs.changedCount();
  perf.setDisplayHz(fHost.displayHz());
  screens.begin();
  labs = std::make_unique<LabRecord>(prefs, fHost.settingsDir(), LabRecord::usualDir());
  if (labs->on())
    fWin.onLayerPress = [this](const View& layer, const View& hit) {
      // only presses inside a Lab's own window, by what was pressed
      const std::string& id = layer.winId;
      if (id != "scalelab" && id != "view.nameLab" && id != "sound lab") return;
      std::string what;  // the nearest named thing under the pointer
      for (const View* v = &hit; v && what.empty() && v != &layer; v = v->parent()) what = v->describe();
      labs->note(id, "press " + what);
    };
  if (fSafe) fWin.setTheme(Theme::kDefault);
  else applyLook();
  prefs.observe([this](const std::string& id) {
    if (id == "look.theme" && !fSwitching) {
      if (fLive || fParts) fLiveOwn = true;
      if (const int dark = fHost.systemDark(); dark >= 0 && prefs.flag("look.follow"))  // picked by hand: this half's theme from now on
        prefs.set(dark ? "look.nightTheme" : "look.dayTheme", Json(prefs.text("look.theme")));
    }
    if (id == "general.autoUpdate" && prefs.flag(id)) {  // switched on: at once, also for a version the user said Later to
      prefs.set("updates.later", Json(""));
      prefs.set("updates.refused", Json(""));
      fUpdateLook = -1;
      checkUpdatesQuietly();
    }
    if (id == "look.follow" || id == "look.dayTheme" || id == "look.nightTheme") followDay(true);
    if (id == "look.ownThemes") offerThemes();
    if (id == "look.stageLive" || id == "live.black" || id == "live.light") fLiveOwn = false;
    if (id == "look.theme" || id == "look.zoom" || id == "look.stageLive" || id == "live.black" || id == "live.light" || id == "live.ground" || id == "live.clips" || id == "look.safe" || id == "look.accentTrack" || id == "look.shade" || id == "look.trackHues") applyLook();
    if (id == "look.language" && lang::set(prefs.text("look.language"))) fWin.wordsChanged();
    if (fClock) static_cast<ClockView*>(fClock)->saveSoon();
  });
  if (fWin.root() && !fClock) fClock = fWin.root()->add<ClockView>(*this);
  cmds.install(fWin);
  const std::string downloads = "https://downloads.fortuan421.com/";
  updater.setFeeds(updateFeeds(info.platform));
  updater.setOlderFeed(downloads + "older-versions/older-versions.json",
                       "https://github.com/Fortuan421/Fortuan/releases/download/older-versions/older-versions.json");
  updater.setOrigin("https://github.com/Audio-lab-DAW/", "https://github.com/Fortuan-Audio/", "https://github.com/Fortuan421/", downloads);
  updater.onFound = [this] {
    const std::string v = updater.manifest().label();
    if (updateMark) updateMark(v);
    if (saidLater(v)) return;
    if (updater.tellOnly()) { notices.post("Fortuan " + v + " is out. Help > Check for Updates has it.", 0, Notices::Once); return; }
    if (fetchUpdate()) return;
    fOffer = !offerUpdate();  // something is open or playing: a line now, the window when the user comes back to the app
    if (fOffer) notices.post("Fortuan " + v + " is out. Help > Check for Updates installs it.", 0, updateBusy && updateBusy() ? Notices::Once : Notices::Loud);
  };
  updater.windowHeight = [this] { return (float)prefs.number("updates.windowHeight"); };
  updater.keepWindowHeight = [this](float h) { prefs.set("updates.windowHeight", Json((double)h)); };
  updater.onLater = [this] {
    prefs.set("updates.later", Json(updater.manifest().label()));
    prefs.set("updates.laterAt", Json(unixNow()));
  };
  updater.onRevert = [this](const std::string& skip) {
    prefs.set("updates.skip", Json(skip));
    prefs.set("updates.later", Json(skip));  // versions without this list know only this one: a day of quiet
    prefs.set("updates.laterAt", Json(unixNow()));
  };
  updater.lastCheck = prefs.number("updates.checked");
  updater.onChecked = [this] { prefs.set("updates.checked", Json(updater.lastCheck)); };
  updater.onReady = [this] {
    if (updateMark) updateMark(updater.manifest().label());
    if (updater.going()) {
      fUpdateWaited = false;
      updateStep(-1);
      return;
    }
    if (updater.bySelf() && updater.installsOnClose()) {
      if (!updater.view) notices.post("Fortuan " + updater.manifest().version + " installs when you close Fortuan.", 0, Notices::Once);
      return;
    }
    if (!updater.view) notices.post("Fortuan " + updater.manifest().version + " is ready. Help > Check for Updates puts it in place.", 1, Notices::Loud);
  };
  updater.automatic = [this] { return prefs.flag("general.autoUpdate"); };
  updater.setAutomatic = [this](bool on) { prefs.set("general.autoUpdate", Json(on)); };
  updater.onHeld = [this] { if (fClock) static_cast<ClockView*>(fClock)->wakeAt(fWin.now() + 2); };
  updater.onRefused = [this] { prefs.set("updates.refused", Json(updater.manifest().label())); };
  updater.onFail = [this] {
    if (!updater.view) notices.post("Update did not work. " + updater.error(), 2, Notices::Loud);
  };
}

void AppFrame::followDay(bool now) {
  const int dark = fHost.systemDark();
  if (dark == fWasDark && !now) return;
  fWasDark = dark;
  if (dark < 0 || !prefs.flag("look.follow")) return;
  fSwitching = true;
  prefs.set("look.theme", Json(prefs.text(dark ? "look.nightTheme" : "look.dayTheme")));
  fSwitching = false;
}

// The look of Live (Ilja, 30 Dec 2026): dark or light, how dark the ground is, and stronger clip colours (CL1: the theme's
// vivid clips and full track colours)
std::string AppFrame::stageTheme() const {
    if (prefs.text("live.light") == "light") return "light";
  if (prefs.text("live.light") == "amber") return "FT-17.32.75.45.60";  // warm, not red: all still reads
  const std::string g = prefs.text("live.ground");
  // As standard Live keeps your own theme: nothing turns darker or harsher when it goes on (Ilja, 31 Dec 2026)
  if (g == "black") return "stage";
  if (g == "near") return "FT-17.32.0.100.262";
  if (g == "grey") return "FT-25.32.0.100.262";
  return prefs.text("look.theme");
}

void AppFrame::applyLook() {
  followDay(false);
  std::string id = prefs.text("look.theme");
  if (!fLiveOwn && fLive && prefs.flag("look.stageLive")) id = "stage";
  if (!fLiveOwn && fParts && prefs.flag("live.black")) id = stageTheme();
  const ThemeFlags f{prefs.flag("look.safe"), prefs.flag("look.accentTrack") ? fHue : -1, (int)std::lround(prefs.number("look.shade")), prefs.text("look.trackHues") != "theme", fParts && prefs.flag("live.clips")};
  if (id != fWin.theme().id || !(f == themeFlags)) {
    themeFlags = f;
    fWin.setTheme(id);
  }
  float z = (float)screens.step(prefs.number("look.zoom"));
  if (z >= Window::kZoomMin && z <= Window::kZoomMax) fWin.setZoom(z);
}

void AppFrame::liveView(bool on) {
  if (on == fLive) return;
  fLive = on;
  fLiveOwn = false;
  if (prefs.flag("look.stageLive")) applyLook();
}

void AppFrame::partsLive(bool on) {
  if (on == fParts) return;
  fParts = on;
  fLiveOwn = false;
  applyLook();
}

void AppFrame::trackColor(uint32_t color) {
  float L = 0, C = 0, h = -1;
  if (color) toOklch(color, L, C, h);
  if (C < 0.03f) h = -1;  // a grey track has no hue to give
  if (h == fHueTo) return;
  fHueFrom = fHue;
  fHueTo = h;
  if (!prefs.flag("look.accentTrack")) { fHue = h; fHueAt = -1; return; }
  if (fHueFrom < 0 || h < 0 || prefs.flag("look.reduceMotion") || !fClock) { fHue = h; fHueAt = -1; applyLook(); return; }
  fHueAt = 0;  // a short way round the circle in four steps, then nothing is asked for any more
  fHueStep = 0;
  fClock->animate();
}

bool AppFrame::hueStep(double now) {
  if (fHueAt < 0) return false;
  if (fHueAt == 0) fHueAt = now;
  const int step = std::min(4, (int)((now - fHueAt) / 0.04) + 1);
  if (step != fHueStep) {
    fHueStep = step;
    const float way = std::fmod(fHueTo - fHueFrom + 540.f, 360.f) - 180.f;
    fHue = step == 4 ? fHueTo : std::fmod(fHueFrom + way * (float)step / 4 + 360.f, 360.f);
    applyLook();
  }
  if (step == 4) fHueAt = -1;
  return step < 4;
}

void AppFrame::offerThemes() {
  const auto all = themeChoices(prefs);
  settingChoices()["look.dayTheme"] = all;
  settingChoices()["look.nightTheme"] = all;
}

void AppFrame::useThemeCode(const ThemeCode& c, const std::string& said) {
  prefs.set("look.theme", Json(printThemeCode(c)));
  if (!said.empty()) fWin.notify(said, 1);
}

bool AppFrame::themePicture(const std::string& path) {
  std::ifstream f(std::filesystem::path(std::u8string(path.begin(), path.end())), std::ios::binary);
  const std::string bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  ThemeCode c;
  if (bytes.empty() || !themeFromPicture(bytes, c)) return false;
  useThemeCode(c, "Theme from the picture. The sliders change it, Save as keeps it");
  return true;
}

void AppFrame::openFromSystem(const std::string& path) {
  if (!fStarted) fOpenFirst.push_back(path);
  else if (openProject) openProject(path);
}

void AppFrame::showStartup() {
  if (prefs.recovered) notices.post("Settings file was damaged. Your last good settings are back", 3, Notices::Loud), prefs.recovered = false;
  if (fCrashed || crash::last()) {  // a crash while closing: the guard had finished already
    std::string body = "Fortuan did not close properly last time.";
    if (fSafe) body += " It has happened " + std::to_string(guard.consecutiveCrashes()) + " times in a row, so it started in safe mode: the default look and no plug-ins.";
    else body += " Start normally, or in safe mode: default look, no plug-ins.";
    auto go = [this](int i) {
      if (i == 0) { fSafe = true; notices.post("Safe mode: default look, plug-ins off", 2, Notices::Loud); }
      else { fSafe = false; applyLook(); }
      if (!fSafe) showStartup();  // the normal start continues
      else fStartupComplete = true;
    };
    if (!askCrash || !askCrash(body, go)) openDialog(fWin, "Start in safe mode?", body, {"Safe mode", "Start normally"}, go);
    fCrashed = false;  // asked once
    return;
  }
  if (!fSoundPlayed && !fSafe && prefs.flag("general.startSound") && playStartSound) {  // with the splash or without it
    fSoundPlayed = true;
    playStartSound();
  }
  fStarting = true;  // the system says "in front" while the splash still covers the window
  auto reopened = std::make_shared<bool>(false);
  // step = true: under the splash, called on every frame until it says it is done, so that the splash goes on drawing
  auto work = [this, reopened](bool step) {
    if (!fSafe && prefs.flag("general.restoreSession")) {
      if (step && reopenStep) {
        const int r = reopenStep();
        if (!r) return false;  // the file is still being read
        *reopened = r > 0;
      }
      else if (reopenLast) *reopened = reopenLast();
      else if (!session.project.empty() && openProject && std::filesystem::exists(std::filesystem::u8path(session.project))) {
        openProject(session.project);
        *reopened = true;
      }
    }
    if (!*reopened && !fSafe && freshSong) freshSong();
    return true;
  };
  auto after = [this, reopened] {
    fStarted = true;
    if (openProject && !fSafe)
      for (const std::string& p : std::exchange(fOpenFirst, {})) { openProject(p); *reopened = true; }
    if (!fSafe && seeSetupOnce && seeSetupOnce()) {}
    else if (!*reopened && !fSafe && firstSetup && firstSetup()) {}
    else if (!*reopened && (prefs.flag("general.startScreen") || (noSong && noSong())) && !fSafe) cmds.run("file.start");
    fStarting = false;
    if (started) started();
    showNews(true);
    checkUpdatesQuietly();
    if (sendWaiting) sendWaiting();
    fStartupComplete = true;
  };
  // task SPN: the splash is the loading screen: it shows first, the project opens under it, the start screen follows it
  if (!fSplashShown && prefs.flag("general.splash")) {
    fSplashShown = true;
    openSplash(fWin, [work] { return work(true); }, after);
    return;
  }
  work(false);
  after();
}

bool AppFrame::saidLater(const std::string& v) const {
  if (prefs.text("updates.skip") == v) return true;
  return prefs.text("updates.later") == v && unixNow() - prefs.number("updates.laterAt") < 24 * 3600;
}

bool AppFrame::fetchUpdate() {
  if (!prefs.flag("general.autoUpdate") || !updater.whyNot().empty()) return false;
  if (prefs.text("updates.refused") == updater.manifest().label()) return false;  // the window says why, after a click
  fOffer = !updater.waitFor().empty();  // the next time the app comes to the front
  if (!fOffer) updater.fetchBySelf();
  return true;
}

bool AppFrame::offerUpdate() {
  if ((updateBusy && updateBusy()) || fWin.topLayer()) return false;  // (a message in the corner is no open window)
  openUpdates(fWin, updater);
  return true;
}

// now = -1: not on a frame, the clock may stand still since a while
void AppFrame::updateStep(double now) {
  if (updater.held()) {  // fetched by itself while a song plays: the rest waits for its end
    updater.goOn();
    if (updater.held() && fClock) static_cast<ClockView*>(fClock)->wakeAt((now < 0 ? fWin.now() : now) + 2);
    return;
  }
  if (!updater.going() || updater.state() != Updater::Ready) { fUpdateAt = -1; return; }
  std::string why = updater.waitFor();  // (a button that is held may be Later)
  const View* top = fWin.topLayer();
  const bool open = top && top->describe() == "updates";
  if (why.empty() && (((!open || fUpdateWaited) && fWin.captured()) || (!open && fWin.keysElsewhere()))) why = "Restarts once nothing else is open.";
  if (why.empty() && open && !fUpdateWaited) { updater.installNow(); return; }  // the user is looking at it
  if (!why.empty()) {
    if (!fUpdateWaited && !updater.view) notices.post("Fortuan " + updater.manifest().version + " is ready. " + why, 1, Notices::Loud);
    fUpdateAt = -1;
    updater.setWait(why);
  } else if (now >= 0 && fUpdateAt < 0) {  // the user did something else meanwhile: a few seconds to say Later
    fUpdateAt = now + 5;
    updater.setWait("Restarts in a few seconds.");
    if (!open) openUpdates(fWin, updater);
  } else if (now >= 0 && now >= fUpdateAt) {
    fUpdateAt = -1;
    updater.installNow();
    return;
  }
  fUpdateWaited = true;
  if (fClock) static_cast<ClockView*>(fClock)->wakeAt(now < 0 ? fWin.now() : fUpdateAt >= 0 ? std::min(fUpdateAt, now + 1) : now + 1);
}

void AppFrame::lookForNews(bool swapped) {
  const std::string seen = prefs.text("updates.seen");  // the version whose changes were shown last
  fNews = seen.empty() ? swapped : compareVersions(updater.current(), seen) > 0;
  if (!fNews) prefs.set("updates.seen", Json(updater.current()));
}

bool AppFrame::showNews(bool overStart) {
  if (!fNews || fStarting || (updateBusy && updateBusy()) || (!overStart && fWin.topLayer())) return false;
  fNews = false;
  const std::string seen = prefs.text("updates.seen");
  prefs.set("updates.seen", Json(updater.current()));
  openChanges(fWin, updater, true, seen);
  return true;
}

void AppFrame::checkUpdatesQuietly() {
  showNews();
  if (fStarting || updateTidy || (!prefs.flag("general.checkUpdates") && !prefs.flag("general.autoUpdate")) || !updater.hasIO() || !updater.fromCI()) return;
  if (updateBusy && updateBusy()) return;
  if (fOffer && updater.state() == Updater::Available) {
    if (saidLater(updater.manifest().label())) fOffer = false;
    else if (!fetchUpdate() && offerUpdate()) fOffer = false;
    return;
  }
  const double t = unixNow();
  if (jobsWait && jobsWait()) return;  // Energy saver: AppCore::energyTurned() calls again
  if (fUpdateLook > 0 && t - fUpdateLook < 4 * 3600) return;
  fUpdateLook = t;
  updater.check(true);
}

void AppFrame::saveSession() {
  fn::frame::saveSession(fHost.settingsDir(), session);
}

void AppFrame::shutdown() {
  if (fDown) return;
  fDown = true;
  if (!fSafe) prefs.save();
  Json last = Json::array();
  for (auto& id : cmds.recent()) last.push(Json(id));
  session.extra.set("recentCommands", last);
  session.extra.set("oftenCommands", cmds.often.toJson());
  session.extra.set("oftenSettings", oftenSettings().toJson());
  fn::frame::saveSession(fHost.settingsDir(), session);
  crash::end();
  guard.finish();
  // the user clicked Update and restart, or Automatic updates has one ready: the swap waits until this process is gone
  updater.closing(restart == NoRestart, systemEnds);
  stopPreparing(true);  // one that is still being unpacked must not hold up the end
  if (restart == NoRestart) return;
  if (restart == RestartSafe) std::ofstream(safeNextFile()) << "1";
  if (relaunch) relaunch();
}

void AppFrame::frameDone(const FrameTiming& t, double dirtyShare) {
  perf.frame(t, dirtyShare);
  if (fStarted && !fStarting && !fWin.topLayer()) screens.tellSoon();
}

ReportHeader AppFrame::reportHeader() {
  ReportHeader h;
  h.version = info.version;
  h.platform = info.platform;
  h.backend = fHost.backendName();
  SkSize s = fWin.size();
  h.window = std::to_string((int)s.width()) + "x" + std::to_string((int)s.height()) + " pt";
  h.displayHz = fHost.displayHz();
  if (engineLines) h.extra = engineLines();
  return h;
}

// a Settings row's command; without a song it says why nothing happens
void AppFrame::runFromSettings(const std::string& id) {
  if (!cmds.run(id) && noSong && noSong()) notices.post("Make or open a project first", 0, Notices::Loud);
}

bool AppFrame::showSettings(std::string_view row) {
  auto run = [this](const std::string& id) { runFromSettings(id); };
  if (!row.empty()) return revealSetting(fWin, prefs, run, row);
  for (View* layer : fWin.layers()) {
    if (layer->winId != "settings") continue;
    fWin.raise(layer, true);
    return true;
  }
  openSettings(fWin, prefs, run);
  return true;
}

void AppFrame::showPerformance() {
  for (View* layer : fWin.layers()) {
    if (layer->winId != "performance") continue;
    fWin.raise(layer, true);
    return;
  }
  PerfPage page = perfPage;
  if (page.tests.empty() && benchmarkSteps) { page.tests = {"Benchmark"}; page.run = [this](int, bool) { cmds.run("help.benchmark"); }; }
  openPerformance(fWin, perf, prefs, [this] { return reportHeader(); }, std::move(page), [this] { cmds.run("view.cpu"); });
}

void AppFrame::registerCommands() {
  auto C = [this](const char* id, const char* title, const char* group, std::function<void()> run, Key key = Key::Unknown,
                  uint32_t mods = 0, const char* kw = "") -> CommandDef& {
    CommandDef d;
    d.id = id; d.title = title; d.group = group; d.run = std::move(run); d.key = key; d.mods = mods; d.keywords = kw;
    return cmds.add(std::move(d));
  };
  C("file.start", "Start screen…", "File", [this] {
      std::vector<Template> own;
      if (myTemplates) own = myTemplates();
      View* start = openStart(fWin, session.recent, {
      [this](const Template& t) { if (newProject) newProject(t); else notices.post("New project: " + t.name, 0, Notices::Quiet); },
      [this](const std::string& p) { if (openProject) openProject(p); },
      [this] { cmds.run("file.open"); },
      [this](bool on) { prefs.set("general.startScreen", Json(on)); },
      std::move(own),
      prefs.text("project.newTemplate"),
      [this](const std::string& key) { prefs.set("project.newTemplate", Json(key)); },
      removeTemplate, songPicture}, prefs.flag("general.startScreen"));
      if (noSong && noSong()) start->dimsUnder = false; }, Key::N, kPrimary, "new project templates recent");
  C("file.open", "Open…", "File", [this] {
      fHost.openFileDialog([this](std::vector<std::string> p) {
        if (p.empty()) return;
        session.addRecent(p[0]);
        if (openProject) openProject(p[0]);
      });
    }, Key::O, kPrimary);
  C("mixer.customise", "Customise Mixer's channels…", "View", [this] { openSettings(fWin, prefs, [this](const std::string& id) { runFromSettings(id); }, "mixer"); }, Key::Unknown, 0, "mixer channel strip hide show slot fader");
  C("app.settings", "Settings…", "File", [this] { openSettings(fWin, prefs, [this](const std::string& id) { runFromSettings(id); }); }, Key::Comma, kPrimary, "preferences options");
  C("app.palette", "Command palette…", "View", [this] { openPalette(fWin, cmds); }, Key::K, kPrimary, "search find run");
  C("app.about", "About Fortuan", "Help", [this] {
      AboutInfo a{info.version, info.release, info.engine, info.build, info.platform, info.product};
      a.checkUpdates = [this] { cmds.run("help.checkUpdates"); };
      if (fillAbout) fillAbout(a);
      openAbout(fWin, a); });
  C("app.quit", "Quit", "File", [this] { if (mayQuit && !mayQuit()) return; shutdown(); fHost.quit(); }, Key::Q, kPrimary);
  C("edit.undoHistory", "Undo history…", "Edit", [this] { if (history) openHistory(fWin, *history); else notices.post("Nothing to undo yet", 0, Notices::Quiet); },
    Key::Unknown, 0, "undo redo list");
  C("project.timeMachine", "Time Machine…", "File", [this] {
      TimeMachineHooks h;
      if (timeMachineFor) h = timeMachineFor();
      if (!h.restore) h.restore = [this](const Snapshot& s, const std::string& d) { if (restoreProject) restoreProject(d, s.label); };
      h.place = [this] { const Json* p = session.extra.find("timeMachine"); return p ? *p : Json(); };
      h.setPlace = [this](const Json& p) { session.extra.set("timeMachine", p); };
      openTimeMachine(fWin, timeMachine, std::move(h));
    }, Key::Unknown, 0, "versions snapshots go back");
  C("project.snapshot", "Keep this version now", "File", [this] {
      if (keepVersion && keepVersion()) notices.post("Version kept", 1, Notices::Quiet);
      else notices.post("No project is open", 0, Notices::Quiet);
    }, Key::Unknown, 0, "save version");
  C("view.themeNext", "Next theme", "View", [this] {
      auto ids = Theme::ids();
      auto it = std::find(ids.begin(), ids.end(), fWin.theme().id);
      prefs.set("look.theme", Json(ids[it == ids.end() ? 0 : (it - ids.begin() + 1) % ids.size()]));
    }, Key::T, kPrimary | kShift, "colour skin look");
  C("view.themePick", "Choose a theme…", "View", [this] {
      std::vector<ui::MenuItem> items;
      int group = 0;
      for (auto& id : Theme::ids()) {
        if (const int g = builtInTheme(id)->group; g != group) {  // the main ones, the colours of other software, more
          group = g;
          ui::MenuItem line;
          line.label = "-";
          items.push_back(std::move(line));
        }
        ui::MenuItem m;
        m.label = builtInTheme(id)->name;
        m.check = true;
        m.checked = id == fWin.theme().id;
        m.run = [this, id] { prefs.set("look.theme", Json(id)); };
        items.push_back(std::move(m));
      }
      for (auto& o : ownThemes(prefs)) {  // the person's own, after the main ones
        ui::MenuItem m;
        m.label = o.name;
        m.check = true;
        m.checked = o.code == fWin.theme().id;
        m.run = [this, code = o.code] { prefs.set("look.theme", Json(code)); };
        const auto line = std::find_if(items.begin(), items.end(), [](const ui::MenuItem& i) { return i.label == "-"; });
        items.insert(line, std::move(m));
      }
      openMenu(fWin, std::move(items), {fWin.size().width() / 2 - 100, 80});
    }, Key::Unknown, 0, "colour skin look");
  C("theme.copyCode", "Copy theme code", "View", [this] {
      fHost.setClipboardText(printThemeCode(themeCodeOf(prefs.text("look.theme"))));
      notices.post("Theme code copied", 1, Notices::Loud);
    }, Key::Unknown, 0, "share colour look");
  C("theme.pasteCode", "Use theme code on clipboard", "View", [this] {
      ThemeCode c;
      if (parseThemeCode(fHost.clipboardText(), c)) useThemeCode(c, "Theme " + printThemeCode(c));
      else notices.post("There is no theme code on the clipboard", 2, Notices::Loud);
    }, Key::Unknown, 0, "share colour look apply");
  C("theme.fromPicture", "Theme from a picture…", "View", [this] {
      fHost.openFileDialog([this](std::vector<std::string> p) {
        if (!p.empty() && !themePicture(p[0])) notices.post("That picture could not be read. PNG, JPEG and WebP work", 2, Notices::Loud);
      });
    }, Key::Unknown, 0, "image photo colours look");
  auto zoomBy = [this](float d) {
    if (!screens.info().id.empty()) {  // a known screen: steps of whole pixels, and back to the size that fits it
      const double z = std::clamp(screens.step(prefs.number("look.zoom")) + (d > 0 ? 0.125 : -0.125), (double)Window::kZoomMin, (double)Window::kZoomMax);
      prefs.set("look.zoom", Json(d == 0 ? screens.normal() : screens.step(z)));
      return;
    }
    float z = std::round((float)(d == 0 ? 1.0 : prefs.number("look.zoom") + d) * 20) / 20;
    prefs.set("look.zoom", Json(std::clamp(z, Window::kZoomMin, Window::kZoomMax)));
  };
  C("view.zoomIn", "Bigger interface", "View", [zoomBy] { zoomBy(0.1f); }, Key::Plus, kPrimary);
  C("view.zoomOut", "Smaller interface", "View", [zoomBy] { zoomBy(-0.1f); }, Key::Minus, kPrimary);
  C("view.zoomReset", "Standard size", "View", [zoomBy] { zoomBy(0); }, Key::Num0, kPrimary);
  settingKeys() = [this](const std::string& row) {
    static const std::map<std::string, std::vector<std::string>> does = {
        {"look.zoom", {"view.zoomIn", "view.zoomOut", "view.zoomReset"}}, {"look.theme", {"view.themeNext"}}, {"performance.hud", {"view.hud"}}};
    const auto at = does.find(row);
    std::string all;  // a button that is a command itself: its own keys
    for (const std::string& id : at != does.end() ? at->second : std::vector<std::string>{row})
      if (cmds.find(id))
        if (const std::string k = cmds.keysText(id); !k.empty()) all += (all.empty() ? "" : "  ") + k;
    return all;
  };
  C("view.closeWindows", "Close all floating windows", "View", [this] {
      for (View* l : fWin.layers()) fWin.closeLayer(l);
    });
  C("view.performance", "Performance test…", "View", [this] { showPerformance(); }, Key::Unknown, 0, "cpu gpu fps report benchmark speed dropout");
  prefs.define("perf.test", Json(0.0));
  prefs.define("perf.trace", Json(false));
  C("view.hud", "Frame-rate read-out", "View", [this] { prefs.set("performance.hud", Json(!prefs.flag("performance.hud"))); }, Key::H, kPrimary | kShift)
      .checked = [this] { return prefs.flag("performance.hud"); };
  addScaleLab(*this, fHost, fWin);  // the ruler, sizes in whole pixels, how sharp things are drawn
  addSettingsTools(*this, fHost, fWin);  // the Workshop: every setting by id, what is changed, backups, resets
  C("view.fullScreen", "Full screen", "View", [this] { fHost.toggleFullScreen(); }, Key::F, kPrimary | kShift);
  C("help.checkUpdates", "Check for updates…", "Help", [this] {
      if (const std::string by = fHost.updatesBy(); !by.empty()) { notices.post("The " + by + " keeps this copy of Fortuan up to date.", 0, Notices::Loud); return; }
      if (!updater.hasIO()) { notices.post("Updates are not available in this build", 0, Notices::Quiet); return; }
      openUpdates(fWin, updater);
      updater.check();
    });
  C("help.revert", "Revert to older version…", "Help", [this] {
      if (const std::string by = fHost.updatesBy(); !by.empty()) { notices.post("The " + by + " keeps this copy of Fortuan up to date.", 0, Notices::Loud); return; }
      if (!updater.hasIO()) { notices.post("Older versions are not available in this build", 0, Notices::Quiet); return; }
      openUpdates(fWin, updater, true);
    }, Key::Unknown, 0, "downgrade go back previous version old");
  C("help.benchmark", "Run benchmark…", "Help", [this] {
      if (!benchmarkSteps) { notices.post("No benchmark steps in this build yet", 2, Notices::Loud); return; }
      fBench.run(benchmarkSteps(), [this] {
        auto rep = makeReport(reportHeader(), perf);
        writeFileAtomic(fHost.settingsDir() + "/benchmark-report.txt", rep);
        writeFileAtomic(fHost.settingsDir() + "/benchmark-report.json", makeReportJson(reportHeader(), perf).dump(true));
        notices.post("Benchmark done; report saved", 1, Notices::Loud);
        cmds.run("view.performance");
      });
      if (fClock) fClock->animate();
    }, Key::Unknown, 0, "speed test");
  auto again = [this](Restart how) {
    if (!relaunch) { notices.post("This build cannot start itself again: quit and open Fortuan", 0, Notices::Loud); return; }
    restart = how;
    cmds.run("app.quit");
  };
  // (only the Mac and Windows apps can start themselves again: main_mac.mm, main_win.cpp)
  C("app.restart", "Restart Fortuan", "Help", [again] { again(RestartNormal); }, Key::Unknown, 0, "reload start again");
  C("help.safeMode", "Restart in safe mode…", "Help", [this, again] {
      openDialog(fWin, "Restart in safe mode?", "Fortuan starts as it came: the default look and no plug-ins. Nothing is deleted, and the next normal start brings everything back.",
                 {"Cancel", "Restart"}, [again](int i) { if (i == 1) again(RestartSafe); });
    });
  C("help.showFolder", "Show settings folder", "Help", [this] { fHost.setClipboardText(fHost.settingsDir()); notices.post("Folder path copied: " + fHost.settingsDir(), 0, Notices::Loud); });
  C("help.shortcuts", "Keyboard shortcuts", "Help", [this] { openKeySettings(fWin, prefs, [this](const std::string& id) { runFromSettings(id); }); },
    Key::Unknown, 0, "keys key sheet hotkeys change key set daw keyboard");
  C("view.notifications", "Notifications…", "View", [this] { notices.openList(); });
  C("edit.settingsSearch", "Search settings…", "View", [this] { openSettings(fWin, prefs, [this](const std::string& id) { runFromSettings(id); }, "", " "); });
}

}  // namespace fn::frame
