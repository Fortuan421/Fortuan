// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NUI stage 6): a song through the linked 421Thalamus (the window app's engine link), headless.
//   fortuan_native_play_test <song.421|.audiolab> [seconds=2]
//   fortuan_native_play_test --dials <song>   (a dial while the song is made anew)
//   fortuan_native_play_test --reductions   (what the gain reduction bars read, one effect after the other)
//   fortuan_native_play_test --pads <song, or new>  (new: the empty song the app starts with; Shapeshift: a loop from the pads through the real engine, also out of its rest)
//   fortuan_native_play_test --starts <song, or new>  (the start of --pads only: loads, wakes and plays, no tempo check)
//   fortuan_native_play_test --ara <folder with an ARA VST3>        (task ARA: the app's ARA host with the real engine;
//                            then --ara-again <folder>: the saved song in a new run)
//   fortuan_native_play_test --plugins <folder with VST3 bundles>   (task NUI13: scan, load one, its parameters/presets)
//   fortuan_native_play_test --plugins-apart <folder with an instrument>   (kept apart, a crash, the recording that takes over)
// Loads the song's scene into the in-process engine (null device on Linux CI), plays, and checks that the playhead
// moves at the song's tempo and that meters come for the song's tracks. Prints one JSON line; exit 0 = all held.
#ifndef _WIN32
#include <signal.h>
#include <unistd.h>
#endif
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <thread>

#include "devices/song_link.h"
#include "devices/track_pick.h"
#include "mixer/mixer.h"
#include "song/engine.h"
#include "files/audio.h"
#include "song/shape.h"
#include "song/pad_moves.h"
#include "song/launcher.h"
#include "pianoroll/sing.h"
#include <fstream>
#include <iterator>

#include "core/templates.h"
#include "ctl/song_pads.h"
#include "perform/deck.h"
#include "plugins/ara_host.h"
#include "plugins/plugins.h"
#include "devices/plug_face.h"
#include "../engine/core/mod_watch.h"
#include "json.h"
#include "song/hands.h"
#include "song/knobs.h"
#include "song/song.h"

namespace thal { bool resting(); }

namespace {
// task NUI13: the plug-in path through the linked engine: scan (child processes = this program), load the first plug-in
// found as a track's instrument or effect, read its parameters, set one, load a preset, ask for its window
int pluginsCheck(const char* argv0, const std::string& folder) {
  using namespace fn::plug;
  fn::song::useThalamus(argv0);
  auto e = fn::song::makeEngine();
  PluginHost h(*e);
  std::string why;
  auto need = [&](bool c, const std::string& w) { std::printf("%s %s\n", c ? "ok  " : "FAIL", w.c_str()); if (!c) why += w + "; "; };
  auto wait = [&](bool& done, double secs) {
    for (int i = 0; i < secs * 50 && !done; ++i) { e->poll(); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
  };
  bool done = false;
  std::string err = "?";
  h.scan([&](const std::string& s) { err = s; done = true; }, {folder});
  wait(done, 120);
  need(done && err.empty() && !h.list().plugins.empty(), "scan finds the plug-ins (" + std::to_string(h.list().plugins.size()) + ", " + std::to_string(h.list().bad.size()) + " failed)" + (err.empty() ? "" : ": " + err));
  if (h.list().plugins.empty()) return 1;
  {  // the look after a start: nothing changed, so nothing is opened, and the list stays
    const size_t was = h.list().plugins.size();
    h.choose(h.formats(), {folder}, false);
    done = false;
    h.look([&](const std::string& s) { err = s; done = true; });
    wait(done, 120);
    size_t still = 0;
    for (auto& p : h.list().plugins) still += p.path.compare(0, folder.size(), folder) == 0;
    need(done && err.empty() && still == was, "a second look keeps the list (" + std::to_string(still) + " of " + std::to_string(was) + ", " + std::to_string(h.list().looked) + " files opened)");
    bool opened = false;
    for (auto& p : h.list().files) opened = opened || (p.first.compare(0, folder.size(), folder) == 0 && p.second.empty());
    need(!opened, "every file has its time stamp");
  }
  const Found f = h.list().plugins[0];
  std::string spec = "{\"path\":\"" + f.path + "\",\"uid\":\"" + f.uid + "\",\"name\":\"" + f.name + "\",\"key\":\"k1\"}";
  std::string node = f.inst ? "{\"id\":\"t1\",\"kind\":\"midi\",\"vol\":0.8,\"pan\":0,\"fx\":[],\"inst\":{\"preset\":\"vst3\",\"vst3\":" + spec + "},\"clips\":[]}"
                            : "{\"id\":\"t1\",\"kind\":\"audio\",\"vol\":0.8,\"pan\":0,\"fx\":[{\"type\":\"vst3\",\"p\":" + spec + "}],\"aclips\":[]}";
  std::string scene = "{\"sr\":48000,\"quantum\":128,\"bpm\":120,\"master\":1,\"masterFx\":[],\"nodes\":[" + node + "],\"inputs\":{\"@master\":[{\"from\":\"t1\"}]}}";
  std::string dir = (std::filesystem::temp_directory_path() / "fn-plug-test").string();
  std::filesystem::create_directories(dir);
  done = false;
  std::string res;
  e->load(scene, dir, [&](bool, std::string r) { res = r; done = true; });
  wait(done, 60);
  need(done && res.find("loaded ") != std::string::npos, "the song with " + f.name + " loads it: " + res.substr(0, 200));
  done = false;
  std::vector<Loaded> L;
  h.loaded([&](std::vector<Loaded> l, std::string) { L = l; done = true; });
  wait(done, 10);
  need(L.size() == 1 && L[0].key == "k1", "pluglist names it by the song's key");
  done = false;
  std::vector<Param> ps;
  std::vector<PresetRef> pr;
  h.params("k1", [&](std::vector<Param> p, std::vector<PresetRef> q, std::string, std::string) { ps = p; pr = q; done = true; });
  wait(done, 10);
  need(!ps.empty(), "parameters read (" + std::to_string(ps.size()) + ", " + std::to_string(pr.size()) + " presets)");
  if (!ps.empty()) {
    auto def = pluginDef(f.name, f.vendor, f.inst, ps, pr);
    need(!def.tabs.empty() && def.params.size() + def.choices.size() > 0, "device description: " + std::to_string(def.tabs.size()) + " tabs");
    done = false;
    std::vector<Value> v;
    h.set("k1", ps[0].id, 0.75, [&](std::vector<Value> x) { v = x; done = true; });
    wait(done, 10);
    need(v.size() == 1 && v[0].id == ps[0].id, "set a parameter: the plug-in answers its text (" + (v.empty() ? std::string("none") : v[0].text) + ")");
  }
  // the names of its own presets, read in a process of its own; a new plug-in that comes with one ("prs") has it loaded
  if (auto names = e->presetNames()) {
    const std::string file = dir + "/names.txt";
    std::filesystem::remove(file);
    const bool ok = names(f.path, f.uid, file, 30, [] { return false; });
    std::ifstream in(file);
    std::vector<std::string> ids;
    for (std::string l; std::getline(in, l);) ids.push_back(l.substr(0, l.find('\t')));
    size_t own = 0;
    bool same = true;
    for (auto& p : pr) if (!p.file) { same = same && own < ids.size() && ids[own] == p.ref; ++own; }
    need(ok && same && own == ids.size(), "presets: their names from a process of its own (" + std::to_string(ids.size()) + (ids.empty() ? "" : ", " + ids.back()) + ")");
    need(!names("/not/there.vst3", "X", file, 30, [] { return false; }), "presets: a plug-in that is not there says so");
    if (ids.size() > 1) {
      auto with = [&](const std::string& prs, const std::string& key) {
        std::string s = scene;
        for (size_t at; (at = s.find("\"key\":\"k1\"")) != std::string::npos;) s.replace(at, 10, "\"key\":\"" + key + "\",\"open\":7,\"prs\":\"" + prs + "\"");
        done = false;
        e->load(s, dir, [&](bool, std::string r) { res = r; done = true; });
        wait(done, 60);
        std::vector<double> v;
        std::string came;
        done = false;
        h.params(key, [&](std::vector<Param> p, std::vector<PresetRef>, std::string, std::string c) { for (auto& x : p) v.push_back(x.v); came = c; done = true; });
        wait(done, 10);
        need(came == prs, "presets: the plug-in came with " + prs);
        return v;
      };
      const auto a = with(ids.front(), "k5"), b = with(ids.back(), "k6");
      need(!a.empty() && a != b, "presets: and they differ");
      with("list:not one of its presets", "k7");
      need(res.find("was not loaded") != std::string::npos, "presets: one it does not have is said");
      done = false;
      e->load(scene, dir, [&](bool, std::string r) { res = r; done = true; });
      wait(done, 60);
      if (f.inst) {  // a click in the Browser: heard through an instance of its own, the song's stays as it is
        fn::song::Song song;
        fm::Value v;
        std::string er;
        fm::json::read("{\"bpm\":120,\"tracks\":[{\"id\":\"l\",\"name\":\"Listen\",\"kind\":\"inst\",\"vol\":0.8,\"pan\":0,\"fx\":[],\"inst\":{\"preset\":\"vst3\",\"vst3\":{\"path\":\"" + f.path + "\",\"uid\":\"" + f.uid + "\",\"key\":\"" +
                           PluginHost::kListenKey + "\",\"prs\":\"" + ids.back() + "\"}},\"clips\":[{\"id\":\"c\",\"name\":\"C\",\"start\":0,\"len\":2,\"off\":0,\"notes\":[{\"p\":57,\"s\":0,\"l\":1,\"v\":0.9}]}]}]}", v, er);
        song.openValue(v, "Listen");
        fn::song::Engine::BounceJob j;
        j.scene = song.sceneJsonOf(v, 48000, dir); j.autoList = "[]"; j.out = dir + "/listen.wav"; j.to = 2; j.tail = 0.5; j.background = true;
        bool ok = false;
        done = false;
        e->bounce(j, dir, [&](bool o, std::string r) { ok = o; res = r; done = true; });
        wait(done, 60);
        std::ifstream w(j.out, std::ios::binary);
        std::string b((std::istreambuf_iterator<char>(w)), {});
        float top = 0;
        for (size_t i = 80; i + 4 <= b.size(); i += 4) { float x; std::memcpy(&x, &b[i], 4); if (std::isfinite(x)) top = std::max(top, std::fabs(x)); }
        need(ok && top > 0.001f && top < 4, "presets: one is heard without a track (" + std::to_string(top) + (ok ? "" : ", " + res) + ")");
        done = false;
        std::vector<Loaded> now;
        h.loaded([&](std::vector<Loaded> l, std::string) { now = l; done = true; });
        wait(done, 10);
        need(now.size() == 2, "presets: beside the song's own plug-in");
        done = false;
        e->load(scene, dir, [&](bool, std::string r) { res = r; done = true; });
        wait(done, 60);
        done = false;
        h.loaded([&](std::vector<Loaded> l, std::string) { now = l; done = true; });
        wait(done, 10);
        need(now.size() == 1 && now[0].key == "k1", "presets: and gone with the next change of the song");
      }
    }
  }
  if (!pr.empty()) {
    done = false;
    std::string perr = "?";
    std::vector<Value> v;
    h.preset("k1", pr.back().ref, [&](std::vector<Value> x, std::string er) { v = x; perr = er; done = true; });
    wait(done, 10);
    need(perr.empty() && !v.empty(), "load a preset: every value comes back");
  }
  done = false;
  fn::frame::Json ans;
  fn::frame::Json a = fn::frame::Json::object();
  a.set("inapp", fn::frame::Json(true));
  h.editor("k1", "open", a, [&](const fn::frame::Json& j) { ans = j; done = true; });
  wait(done, 10);
  need(done, "editor: answered (" + ans.dump().substr(0, 120) + ")");
  // its settings: changed, saved with the song, opened again in a fresh song and in a duplicate
  const Param* turned = nullptr;  // (a switch would only hold its two ends)
  for (auto& q : ps) if (!turned && q.steps == 0 && !q.ro) turned = &q;
  if (turned) {
    fn::song::Song s;
    std::string er;
    fm::Value v;
    const std::string dev = f.inst ? "\"kind\":\"midi\",\"fx\":[],\"clips\":[],\"inst\":{\"preset\":\"vst3\",\"vst3\":" + spec + "}"
                                   : "\"kind\":\"audio\",\"aclips\":[],\"fx\":[{\"id\":\"f1\",\"type\":\"vst3\",\"on\":true,\"p\":" + spec + "}]";
    fm::json::read("{\"bpm\":120,\"tracks\":[{\"id\":\"t1\",\"name\":\"A\",\"vol\":0.8,\"pan\":0," + dev + "}]}", v, er);
    s.openValue(v, "Plug");
    h.onState = [&](const std::string& k, const std::string& st, bool) { s.setPlugState(k, st); };
    std::string last;  // what the engine said to the last song
    auto play = [&](const fn::song::Song& x) {
      done = false;
      bool ok = false;
      std::string r;
      e->load(x.sceneJson(48000, dir), dir, [&](bool o, std::string a) { ok = o; r = a; done = true; });
      wait(done, 60);
      if (!ok || r.find("not loaded") != std::string::npos) need(false, std::string("settings: the song goes into the engine (") + (done ? r.substr(0, 400) : "no answer") + ")");
      last = r;
    };
    auto value = [&](const std::string& k) {
      double got = -1;
      done = false;
      std::string why;
      h.params(k, [&](std::vector<Param> p, std::vector<PresetRef>, std::string er, std::string) { for (auto& q : p) if (q.id == turned->id) got = q.v; why = er; done = true; });
      wait(done, 10);
      if (got < 0) std::printf("     %s has no value: %s; the song before it: %s\n", k.c_str(), done ? why.c_str() : "no answer", last.substr(0, 900).c_str());
      return got;
    };
    auto turn = [&](double to) { done = false; h.set("k1", turned->id, to, [&](std::vector<Value>) { done = true; }); wait(done, 10); return value("k1"); };
    play(s);
    const double a1 = turn(0.9), a2 = turn(0.2);
    need(std::fabs(a1 - a2) > 0.05, "settings: the parameter moves");
    const bool read = h.settle();
    need(read && !s.plugState("k1").empty(), "settings: the plug-in's text comes into the song (" + std::to_string(s.plugState("k1").size()) + " bytes)");
    const std::string file = dir + "/plug.421";
    need(s.save(file, er), "settings: saved " + er);
    play(s);
    turn(0.9);  // changed after the save
    play(s);    // an edit of the same song: the plug-in keeps what it is set to
    need(std::fabs(value("k1") - a1) < 0.01, "settings: another edit of the song does not set the plug-in back");
    fn::song::Song t;
    need(t.open(file, er), "settings: the file opens " + er);
    play(t);
    need(std::fabs(value("k1") - a2) < 0.01, "settings: opened again, the plug-in stands as it was saved (" + std::to_string(value("k1")) + ")");
    h.onState = [&](const std::string& k, const std::string& st, bool) { t.setPlugState(k, st); };
    turn(0.9);
    t.duplicateTracks({0});
    std::string k2;
    if (t.value().get("tracks").size() == 2) {
      const fm::Value T2 = t.value().get("tracks").at(1), p2 = fn::dev::songPlug(f.inst ? T2.get("inst") : T2.get("fx").at(0));
      if (p2.isObj()) k2 = std::string(p2.get("key").str());
    }
    play(t);
    need(!k2.empty() && k2 != "k1" && std::fabs(value(k2) - a1) < 0.01, "settings: a duplicated track's plug-in starts as the first one stands (" + std::to_string(value(k2)) + ")");
  }
  h.onState = nullptr;
  // the host lets go of the engine first (it was made after it)
  std::printf("{\"ok\":%s,\"why\":\"%s\"}\n", why.empty() ? "true" : "false", why.c_str());
  return why.empty() ? 0 : 1;
}

// Plug-ins kept apart (docs/native-ui/plugins.md): the same sound as inside, a crash that takes nothing with it, and the
// recording that takes over. The folder: an instrument that sounds (al-strict-synth).
int pluginsApart(const char* argv0, const std::string& folder) {
  using namespace fn::plug;
  std::thread([] {  // it runs on the Mac mini that others wait for: it never hangs there
    std::this_thread::sleep_for(std::chrono::seconds(180));
    std::printf("FAIL it hangs\n");
    std::fflush(stdout);
    std::_Exit(3);
  }).detach();
  fn::song::useThalamus(argv0);
  auto e = fn::song::makeEngine();
  PluginHost h(*e);
  std::string why;
  auto need = [&](bool c, const std::string& w) { std::printf("%s %s\n", c ? "ok  " : "FAIL", w.c_str()); std::fflush(stdout); if (!c) why += w + "; "; };
  std::vector<std::pair<std::string, fn::song::Meter>> m;
  float top = 0;
  auto turn = [&](double secs, const std::function<bool()>& until) {  // the app's own loop: answers, meters
    top = 0;
    for (const auto t0 = std::chrono::steady_clock::now(); std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() < secs;) {
      e->poll();
      if (e->meters(m)) for (auto& [id, v] : m) if (id == "t1") top = std::max(top, std::max(v.l, v.r));
      if (until && until()) return true;
      e->waitFor([] { return false; }, 0.006);  // (the plug-ins' calls for the main thread run in there)
    }
    return !until;
  };
  bool done = false;
  std::string err = "?";
  h.scan([&](const std::string& s) { err = s; done = true; }, {folder});
  turn(60, [&] { return done; });
  const Found* f = nullptr;
  for (auto& p : h.list().plugins) if (p.inst && !f) f = &p;
  need(f, "an instrument is found " + err);
  if (!f) return 1;
  auto children = [&] { return e->pluginProcesses(); };
  const std::string dir = (std::filesystem::temp_directory_path() / "fn-apart").string();
  std::filesystem::create_directories(dir);
  std::string key = "k1", vol = "0.8";
  auto inJson = [](std::string p) {  // (a Windows path)
    for (size_t at = 0; (at = p.find('\\', at)) != std::string::npos; at += 2) p.insert(at, 1, '\\');
    return p;
  };
  auto song = [&](const std::string& rec) {
    std::string notes;
    for (int i = 0; i < 64; ++i) notes += std::string(i ? "," : "") + "{\"p\":" + std::to_string(48 + i % 12) + ",\"s\":" + std::to_string(i) + ",\"l\":0.9,\"v\":0.9}";
    fm::Value v;
    std::string er;
    fm::json::read("{\"bpm\":120,\"tracks\":[{\"id\":\"t1\",\"name\":\"A\",\"kind\":\"inst\",\"vol\":" + vol + ",\"pan\":0,\"fx\":[],\"inst\":{\"preset\":\"vst3\",\"vst3\":{\"path\":\"" + inJson(f->path) + "\",\"uid\":\"" + f->uid + "\",\"name\":\"" + f->name +
                       "\",\"key\":\"" + key + "\"}},\"clips\":[{\"id\":\"c\",\"name\":\"C\",\"start\":0,\"len\":64,\"off\":0,\"notes\":[" + notes + "]}]}]}", v, er);
    fn::song::Song s;
    s.openValue(v, "Apart");
    std::string sc = s.sceneJsonOf(v, 48000, dir);
    if (!rec.empty()) {
      const size_t at = sc.find("\"id\":\"t1\"");
      if (at != std::string::npos) sc.insert(at, "\"rec\":{\"f\":\"" + inJson(rec) + "\",\"g\":2,\"n\":0},");  // (the bounce went through the master's 6 dB of headroom; the app records without it)
    }
    return sc;
  };
  auto bounce = [&](const std::string& out) {
    fn::song::Engine::BounceJob j;
    j.scene = song(""); j.autoList = "[]"; j.out = dir + "/" + out; j.to = 16; j.tail = 0.5; j.background = true;
    bool ok = false;
    std::string res;
    done = false;
    const auto t0 = std::chrono::steady_clock::now();
    e->bounce(j, dir, [&](bool o, std::string r) { ok = o; res = r; done = true; });
    turn(60, [&] { return done; });
    need(ok, out + " is rendered " + (ok ? "in " + std::to_string(std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count()) + " s" : res));
    std::ifstream w(j.out, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(w)), {});
  };
  const std::string inside = bounce("inside.wav");
  need(children().empty(), "inside: no process of its own");
  e->setPluginsApart(true);
  const std::string apart = bounce("apart.wav");
  float loud = 0, off = 0;
  for (size_t i = 80; i + 4 <= std::min(inside.size(), apart.size()); i += 4) {
    float a, b;
    std::memcpy(&a, &inside[i], 4);
    std::memcpy(&b, &apart[i], 4);
    loud = std::max(loud, std::fabs(a));
    off = std::max(off, std::fabs(a - b));
  }
  need(inside.size() == apart.size() && loud > 0.01f, "the instrument sounds (" + std::to_string(loud) + ")");
  need(off < 1e-6f, "kept apart it sounds the same (off by " + std::to_string(off) + ")");

  std::vector<std::string> told;
  h.onTrouble = [&](const std::string& k, const std::string& what, const std::string&) { told.push_back(k + " " + what); };
  auto shut = [&](std::string sc) {  // the master is shut: a check on somebody's Mac is not heard (the track's own meter comes before it)
    const size_t at = sc.rfind("\"master\":"), num = at + 9;
    if (at != std::string::npos) sc.replace(num, sc.find_first_of(",}", num) - num, "0");
    need(at != std::string::npos, "the speakers stay silent");
    return sc;
  };
  auto load = [&](const std::string& scene) {
    const std::string sc = shut(scene);
    bool ok = false;
    std::string res;
    done = false;
    e->load(sc, dir, [&](bool o, std::string r) { ok = o; res = r; done = true; });
    turn(30, [&] { return done; });
    need(ok && res.find("not loaded") == std::string::npos, "the song goes into the engine");
  };
  const std::string opened = song("");
  load(opened);
  need(children().size() == 1, "one process holds the plug-in");
  std::vector<Param> ps;
  done = false;
  h.params("k1", [&](std::vector<Param> p, std::vector<PresetRef>, std::string, std::string) { ps = p; done = true; });
  turn(10, [&] { return done; });
  need(!ps.empty(), "its parameters come through (" + std::to_string(ps.size()) + ")");
  e->play(0);
  turn(1.5, nullptr);
  need(top > 0.01f, "it plays (" + std::to_string(top) + ")");
  auto crash = [&] { told.clear(); for (unsigned long p : children()) {
#ifdef _WIN32
      std::system(("taskkill /F /PID " + std::to_string(p) + " > NUL").c_str());
#else
      kill((pid_t)p, SIGKILL);
#endif
    }
  };
  crash();
  need(turn(3, [&] { return !told.empty(); }) && told[0] == "k1 crash", "a crash is told");
  need(e->playing(), "the song plays on");
  need(turn(10, [&] { return !told.empty() && told.back() == "k1 back"; }), "the plug-in comes back by itself");
  turn(1.2, nullptr);
  need(top > 0.01f, "and sounds again (" + std::to_string(top) + ")");
  crash();
  need(turn(10, [&] { return !told.empty() && told.back() == "k1 gone"; }), "one that crashes again at once stays away");
  turn(0.6, nullptr);
  turn(0.6, nullptr);
  need(top < 0.001f && e->playing(), "it is silent then, the song still plays");
  need(h.down("k1").state == fn::dev::PlugDown::Off && h.stops(f->path, f->uid) == 2, "it counts as off, and its two stops are remembered");
  load(opened);  // (the same opening of the song: its number is in the scene)
  need(children().empty() && h.down("k1").state == fn::dev::PlugDown::Off, "a change of the song does not load it again");
  told.clear();
  h.again("k1");
  need(turn(10, [&] { return !told.empty(); }) && told.back() == "k1 back" && children().size() == 1, "a hand does");
  e->play(0);
  turn(1.2, nullptr);
  need(top > 0.01f && h.down("k1").state == fn::dev::PlugDown::Fine, "and it sounds again (" + std::to_string(top) + ")");
  e->stop();
  key = "k2";  // another plug-in than the one that stays away
  load(song(dir + "/inside.wav"));
  e->play(0);
  turn(1.5, nullptr);  // it comes back just after a note began: half a second to the next one
  const float own = top;
  crash();
  turn(3, [&] { return !told.empty(); });
  // every report from the crash until it is back, not windows of time: loading it can hold this thread longer than one
  int reports = 0;
  double held = 0, silent = 0, since = -1;
  const auto t0 = std::chrono::steady_clock::now();
  auto last = t0;
  auto secs = [](auto a, auto b) { return std::chrono::duration<double>(b - a).count(); };
  for (double back = -1; secs(t0, last) < 6 && (back < 0 || secs(t0, last) - back < 0.6 || reports <= 10);) {   // (a busy machine hears from the meters less often: listen until there are enough)
    e->poll();
    const auto now = std::chrono::steady_clock::now();
    held = std::max(held, secs(last, now));
    if (e->meters(m)) {
      ++reports;
      for (auto& [id, v] : m) if (id == "t1") {
        const float l = std::max(v.l, v.r);
        if (l > own * 0.05f) since = -1;  // (a note that fades is no gap: the test synth's falls to a tenth before the next one)
        else { if (since < 0) since = secs(t0, now); silent = std::max(silent, secs(t0, now) - since); }
      }
    }
    last = now;
    if (back < 0 && !told.empty() && told.back() == "k2 back") {
      back = secs(t0, now);
      vol = "0.7";  // and the song changes just then: the recording goes on
      e->load(shut(song(dir + "/inside.wav")), dir, [](bool, std::string) {});
    }
    e->waitFor([] { return false; }, 0.006);
  }
  std::printf("     %d reports, silent for %.3f s at most, this thread held for %.3f s at most\n", reports, silent, held);
  need(own > 0.01f && reports > 10 && silent < 0.15, "with a recording the track sounds on (" + std::to_string(own) + ")");
  e->stop();
  h.onTrouble = nullptr;
  std::printf("{\"ok\":%s,\"why\":\"%s\"}\n", why.empty() ? "true" : "false", why.c_str());
  return why.empty() ? 0 : 1;
}

// a lane on a plug-in's own level, for every synth and effect of a folder that has one: at 0 it is quieter than at 1, both ways
int pluginLanes(const char* argv0, const std::string& folder) {
  using namespace fn::plug;
  fn::song::useThalamus(argv0);
  auto e = fn::song::makeEngine();
  PluginHost h(*e);
  int bad = 0, moved = 0;
  auto need = [&](bool c, const std::string& w) { std::printf("%s %s\n", c ? "ok  " : "FAIL", w.c_str()); if (!c) ++bad; };
  bool done = false;
  auto wait = [&](double secs) { for (int i = 0; i < secs * 50 && !done; ++i) { e->poll(); std::this_thread::sleep_for(std::chrono::milliseconds(20)); } };
  h.scan([&](const std::string&) { done = true; }, {folder});
  wait(120);
  const std::string dir = (std::filesystem::temp_directory_path() / "fn-plug-lanes").string();
  std::filesystem::create_directories(dir + "/audio");
  int tried = 0;
  bool waved = false;  // one is enough for the modulator
  for (const Found& f : h.list().plugins) {
    if (f.path.compare(0, folder.size(), folder) != 0 || tried >= 6) continue;
    fn::song::Song s;
    std::string er;
    fm::Value v;
    const std::string spec = "{\"path\":\"" + f.path + "\",\"uid\":\"" + f.uid + "\",\"name\":\"" + f.name + "\",\"key\":\"k1\"}";
    const std::string notes = "[{\"id\":\"c1\",\"name\":\"C\",\"start\":0,\"len\":64,\"off\":0,\"notes\":[{\"p\":60,\"s\":0,\"l\":64,\"v\":1}]}]";
    fm::json::read("{\"bpm\":120,\"tracks\":[{\"id\":\"t1\",\"name\":\"A\",\"kind\":\"midi\",\"vol\":0.8,\"pan\":0,\"clips\":" + notes + "," +
                       (f.inst ? "\"fx\":[],\"inst\":{\"preset\":\"vst3\",\"vst3\":" + spec + "}" : "\"inst\":{\"preset\":\"saw\"},\"fx\":[{\"id\":\"f1\",\"type\":\"vst3\",\"on\":true,\"p\":" + spec + "}]") + "}]}", v, er);
    s.openValue(v, "Lanes");
    done = false;
    e->load(s.sceneJson(48000, dir), dir, [&](bool, std::string) { done = true; });
    wait(60);
    done = false;
    std::vector<Param> ps;
    h.params("k1", [&](std::vector<Param> p, std::vector<PresetRef>, std::string, std::string) { ps = p; done = true; });
    wait(10);
    const Param* q = nullptr;
    for (auto& p : ps) if (!q && !p.ro && p.steps == 0 && (p.name == "Level" || p.name == "Gain" || p.name == "Volume" || p.name == "Output")) q = &p;
    if (!q) continue;
    ++tried;
    const std::string pid = std::string(f.inst ? "i:t1:" : "f:t1:f1:") + "p" + std::to_string(q->id);
    need((bool)fn::song::findKnob(s.value().get("tracks"), pid), f.name + ": its " + q->name + " is a knob for lanes, before a panel read it");
    auto loud = [&](double at) {
      s.pauto[pid] = {{0, at, 0}, {64, at, 0}};
      e->setAuto(s.autoListJson({}));
      e->play(0);
      std::vector<std::pair<std::string, fn::song::Meter>> m;
      float most = 0;
      for (int i = 0; i < 60; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        e->poll();
        if (e->meters(m) && i > 25) for (auto& [id, x] : m) if (id == "t1") most = std::max(most, x.l);
      }
      e->stop();
      return most;
    };
    const float a = loud(0), b = loud(1), c = loud(0);
    const bool ok = b > 0.001f && b > a * 1.5f && b > c * 1.5f;
    if (b > 0.001f) { need(ok, f.name + ": the lane moves its " + q->name + " (" + std::to_string(a) + ", " + std::to_string(b) + ", " + std::to_string(c) + ")"); moved += ok; }
    else std::printf("     %s: no sound here\n", f.name.c_str());
    if (!ok || waved) continue;
    // a slow LFO on the same knob, no lane: the level goes up and down around where the plug-in stands
    s.pauto.clear();
    fm::Value M;
    fm::json::read("[{\"id\":\"m1\",\"type\":\"lfo\",\"p\":{\"sh\":0,\"sync\":2,\"syn\":true},\"routes\":[{\"pid\":\"" + pid + "\",\"d\":0.4}]}]", M, er);
    s.setTrackDevices(0, "mods", M, false);
    need(s.autoListJson({}) == "[]", f.name + ": a modulator waits until the plug-in is read");
    fn::dev::setFaceDef("k1", pluginDef(f.name, f.vendor, f.inst, ps, {}));
    fn::dev::makePlugFace("k1").v["p" + std::to_string(q->id)] = 0.5;
    e->setAuto(s.autoListJson({}));
    e->play(0);
    std::vector<std::pair<std::string, fn::song::Meter>> m;
    float lo = 9, hi = 0;
    for (int i = 0; i < 150; ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      e->poll();
      if (e->meters(m) && i > 25) for (auto& [id, x] : m) if (id == "t1") { lo = std::min(lo, x.l); hi = std::max(hi, x.l); }
    }
    e->stop();
    waved = true;
    fn::dev::clearPlugFaces();
    need(hi > lo * 2 && hi > 0.001f, f.name + ": a modulator moves it, too (" + std::to_string(lo) + " to " + std::to_string(hi) + "; " + s.autoListJson({}).substr(0, 120) + ")");
  }
  need(moved > 0, "lanes move plug-ins: " + std::to_string(moved) + " of " + std::to_string(tried));
  return bad ? 1 : 0;
}

// task ARA: an ARA plug-in (Celemony's test plug-in in CI) through the linked engine and the app's own ARA host: the song's
// clip is played by it, its notes are read, its edits come into the song, are saved, and stand again in a fresh engine
int araCheck(const char* argv0, const std::string& folder, bool again) {
  using namespace fn::plug;
  fn::song::useThalamus(argv0);
  int bad = 0;
  auto need = [&](bool c, const std::string& w) { std::printf("%s %s\n", c ? "ok  " : "FAIL", w.c_str()); std::fflush(stdout); if (!c) ++bad; };
  auto put = [](const std::string& f, const std::string& t) { std::ofstream o(f, std::ios::binary); o << t; };
  auto get = [](const std::string& f) { std::ifstream i(f, std::ios::binary); return std::string(std::istreambuf_iterator<char>(i), {}); };
  const std::string dir = (std::filesystem::temp_directory_path() / "fn-ara-test").string();
  std::filesystem::create_directories(dir);
  const std::string file = dir + "/ara.421";
  std::string err, notes1, docs1;
  // two runs, as the app is closed and started again (and the plug-in's calls stay on one thread per run)
  if (!again) {
    auto e = fn::song::makeEngine();
    PluginHost h(*e);
    auto wait = [&](bool& done, double secs) {
      for (int i = 0; i < secs * 50 && !done; ++i) { e->poll(); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
    };
    bool done = false;
    h.scan([&](const std::string& s) { err = s; done = true; }, {folder});
    wait(done, 120);
    const Found* f = nullptr;
    for (auto& p : h.list().plugins) if (!f && p.ara && p.fx) f = &p;
    need(f != nullptr, "scan finds an ARA effect" + (f ? " (" + f->name + ")" : std::string()));
    if (!f) return 1;
    h.setAraClips(true);
    AraHost a(h);
    a.alive = [](const fn::song::Song*) { return true; };
    fn::song::Song s;
    fm::Value v;
    fm::json::read("{\"bpm\":120,\"tracks\":[]}", v, err);
    s.openValue(v, "ARA");
    s.writeAudio(dir + "/audio", err);
    std::vector<float> w(48000 * 2);
    for (size_t i = 0; i < w.size(); ++i) w[i] = 0.5f * std::sin(i * 0.0576f);
    const std::string buf = s.addAudio(w, w, 48000, err);
    int at = -1;
    const std::string clip = s.addAudioClip(-1, buf, 0, "Voice", &at);
    need(at >= 0 && !clip.empty(), "a track with one audio clip");
    if (at < 0) return 1;
    fm::Value fx;
    fm::json::read("[{\"id\":\"f1\",\"type\":\"vst3\",\"on\":true,\"p\":{\"path\":\"" + f->path + "\",\"uid\":\"" + f->uid + "\",\"name\":\"" + f->name + "\"}}]", fx, err);
    {
      fm::Tx t = s.store().begin("Add");
      t.set({fm::Seg::key(fm::key("tracks")), fm::Seg::idx((uint32_t)at), fm::Seg::key(fm::key("fx"))}, fx);
      t.commit();
    }
    const fm::Value p0 = fn::dev::songPlug(s.value().get("tracks").at((size_t)at).get("fx").at(0));
    const std::string key = p0.isObj() && p0.get("key").isStr() ? std::string(p0.get("key").str()) : std::string();
    need(!key.empty(), "the plug-in has its key in the song");
    auto play = [&](fn::song::Song& x) {
      a.open(&x);
      done = false;
      std::string res;
      e->load(x.sceneJson(48000, dir + "/audio"), dir, [&](bool, std::string r) { res = r; done = true; });
      wait(done, 60);
      return res;
    };
    const std::string res = play(s);
    need(res.find("loaded ") != std::string::npos, "the song loads: " + res.substr(0, 160));
    auto notesOf = [&](AraHost& A, const std::string& k, const std::string& c, bool& pending) {
      std::string out;
      for (int i = 0; i < 100; ++i) {  // the plug-in analyses the sound first
        done = false;
        bool ok = false;
        A.notes(k, c, [&](bool o, bool pe, const fn::frame::Json& n, std::string er) { ok = o; pending = pe; out = n.dump(); if (!o) err = er; done = true; });
        wait(done, 10);
        if (ok && !pending) return out;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
      }
      return std::string();
    };
    bool pending = true;
    notes1 = notesOf(a, key, clip, pending);
    need(notes1.size() > 2, "the plug-in's notes of the clip are read by the clip's id (" + std::to_string(notes1.size()) + " bytes) " + err);
    need(a.live(), "the ARA host knows a plug-in works in the song");
    need(a.settle(10), "the edits are read before a save");
    docs1 = araDocsText(s);
    need(s.viewValue("ara").get("docs").size() == 1 && docs1.size() > 40, "the edits are in the song (" + std::to_string(docs1.size()) + " bytes)");
    const int reads = a.reads;
    a.settle(10);
    need(a.reads == reads + 1 && araDocsText(s) == docs1, "reading again changes nothing");
    if (const auto pids = e->pluginProcesses(); !pids.empty()) {  // kept apart (AL_PLUG_APART=1): its process ends while the song plays
      need(pids.size() == 1, "the plug-in runs in a process of its own");
      e->play(0);
#ifdef _WIN32
      std::system(("taskkill /F /PID " + std::to_string(pids[0]) + " > NUL").c_str());
#else
      kill((pid_t)pids[0], SIGKILL);
#endif
      std::string n2;
      for (int i = 0; i < 100 && n2 != notes1; ++i) {
        done = false;
        a.notes(key, clip, [&](bool o, bool pe, const fn::frame::Json& n, std::string) { n2 = o && !pe ? n.dump() : ""; done = true; });
        wait(done, 10);
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
      }
      const auto now = e->pluginProcesses();
      need(n2 == notes1 && now.size() == 1 && now[0] != pids[0], "it ended and is back by itself, with its clips and its edits");
      e->stop();
      need(a.settle(10) && araDocsText(s) == docs1, "and the song still has the same edits");
    }
    need(s.save(file, err), "saved " + err);
    fn::song::Song none;
    fm::json::read("{\"bpm\":120,\"tracks\":[]}", v, err);
    none.openValue(v, "Empty");
    play(none);
    done = false;
    std::vector<Loaded> L;
    h.loaded([&](std::vector<Loaded> l, std::string) { L = l; done = true; });
    wait(done, 10);
    need(L.empty(), "another song: the plug-in is let go");
    put(dir + "/notes.txt", notes1);
    put(dir + "/docs.txt", docs1);
  } else {
    notes1 = get(dir + "/notes.txt");
    docs1 = get(dir + "/docs.txt");
    need(notes1.size() > 2 && docs1.size() > 40, "the first run left its notes and edits");
    auto e = fn::song::makeEngine();
    PluginHost h(*e);
    auto wait = [&](bool& done, double secs) {
      for (int i = 0; i < secs * 50 && !done; ++i) { e->poll(); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
    };
    bool done = false;
    h.scan([&](const std::string&) { done = true; }, {folder});
    wait(done, 120);
    h.setAraClips(true);
    AraHost a(h);
    a.alive = [](const fn::song::Song*) { return true; };
    fn::song::Song t;
    need(t.open(file, err), "the file opens " + err);
    t.writeAudio(dir + "/audio", err);
    need(araDocsText(t) == docs1, "with the edits in it");
    a.open(&t);
    need(a.loads == 1 && a.live(), "a fresh engine gets the saved edits before the song");
    std::string res;
    e->load(t.sceneJson(48000, dir + "/audio"), dir, [&](bool, std::string r) { res = r; done = true; });
    done = false;
    wait(done, 60);
    need(res.find("loaded ") != std::string::npos, "the opened song loads: " + res.substr(0, 160));
    const fm::Value T = t.value().get("tracks").at(0);
    const fm::Value p0 = fn::dev::songPlug(T.get("fx").at(0));
    const std::string key = p0.isObj() ? std::string(p0.get("key").str()) : std::string();
    const std::string clip = t.tracks.empty() || t.tracks[0].clips.empty() ? std::string() : t.tracks[0].clips[0].id;
    std::string out;
    bool ok = false, pending = true;
    done = false;
    a.notes(key, clip, [&](bool o, bool pe, const fn::frame::Json& n, std::string) { ok = o; pending = pe; out = n.dump(); done = true; });
    wait(done, 10);
    need(ok && !pending && out == notes1, "the plug-in stands as it was saved: the same notes at once, without a new analysis");
    need(a.settle(10) && araDocsText(t).size() > 40, "and its edits are read again");
  }
  std::printf("{\"ok\":%s}\n", bad ? "false" : "true");
  std::fflush(stdout);
  std::_Exit(bad ? 1 : 0);  // as the engine's own programs end: the plug-ins stay loaded to the last moment, nothing unloads them
}

// what the gain reduction bars show: each effect that turns the sound down, on a loud (the gate: a faint) sound in 421Thalamus
int reductionsCheck() {
  using namespace fn;
  const std::string dir = (std::filesystem::temp_directory_path() / "fn-reduction-test").string();
  std::filesystem::create_directories(dir);
  int bad = 0;
  auto need = [&](bool c, const std::string& w) { std::printf("%s %s\n", c ? "ok  " : "FAIL", w.c_str()); if (!c) ++bad; };
  song::Song s;
  std::string err;
  fm::Value empty;
  fm::json::read("{\"bpm\":120,\"tracks\":[]}", empty, err);
  s.openValue(empty, "Reductions");
  s.writeAudio(dir + "/audio", err);  // the folder the sounds below go into
  auto tone = [](float a) {  // low, mid and high together, so every band has work
    std::vector<float> v(48000 * 4);
    for (size_t i = 0; i < v.size(); ++i) v[i] = a * (0.4f * std::sin(i * 0.01309f) + 0.3f * std::sin(i * 0.1309f) + 0.3f * std::sin(i * 0.8508f));
    return v;
  };
  const std::vector<float> loud = tone(0.95f), faint = tone(0.0005f);
  const std::string lb = s.addAudio(loud, loud, 48000, err), fb = s.addAudio(faint, faint, 48000, err);
  // the last three have no reduction of their own in the engine's reports before the Mixer's live signs (part 4)
  const char* types[] = {"comp", "limit", "gate", "duck", "glue", "dbus", "ott", "mband", "deess", "reson", "side", "ftvs", "shaper", "ftsf"};
  std::unordered_map<std::string, std::string> watch;
  std::vector<std::pair<std::string, std::string>> ids;  // type, effect id
  std::string first;
  for (const char* ty : types) {
    int at = -1;
    s.addAudioClip(-1, std::string(ty) == "gate" ? fb : lb, 0, ty, &at);
    const ui::FxInfo* fi = ui::fxInfo(ty);
    if (at < 0 || !fi) { need(false, std::string(ty) + ": a track with the effect"); continue; }
    if (first.empty()) first = s.tracks[(size_t)at].id;
    s.addFx(at, ty, fi->defaults);
    auto set = [&](const char* k, fm::Value v) {
      fm::Tx t = s.store().begin("Set");
      t.set({fm::Seg::key(fm::key("tracks")), fm::Seg::idx((uint32_t)at), fm::Seg::key(fm::key("fx")), fm::Seg::idx(0), fm::Seg::key(fm::key("p")), fm::Seg::key(fm::key(k))}, std::move(v));
      t.commit();
    };
    if (std::string(ty) == "limit") set("gain", fm::Value::num(12));
    if (std::string(ty) == "dbus") set("comp", fm::Value::boolean(true));
    if (std::string(ty) == "ftvs") {  // the Volume Shaper does nothing without a curve: a duck on every beat, as a new one in the app has
      fm::Value pts;
      fm::json::read(R"([{"x":0,"y":0,"c":-0.5},{"x":0.28,"y":1,"c":0},{"x":1,"y":1,"c":0}])", pts, err);
      set("pts", pts);
      set("cyc", fm::Value::str("1/4"));
    }
    if (std::string(ty) == "shaper") {  // so does the LFO Shaper: a gate
      fm::Value pts;
      fm::json::read(R"([{"x":0,"y":1,"c":0},{"x":0.5,"y":1,"c":0},{"x":0.501,"y":0,"c":0},{"x":1,"y":0,"c":0}])", pts, err);
      set("pts", pts);
      set("rsync", fm::Value::str("1/4"));
    }
    if (std::string(ty) == "ftsf") {  // and Step FX without a step: every second one a Gate
      fm::Value st;
      fm::json::read(R"([{"t":0,"a":0.6},{"t":3,"a":0.6},{"t":0,"a":0.6},{"t":3,"a":0.6}])", st, err);
      set("steps", st);
    }
    if (std::string(ty) == "duck") {
      const std::vector<fm::Seg> at0 = {fm::Seg::key(fm::key("tracks")), fm::Seg::idx((uint32_t)at), fm::Seg::key(fm::key("fx")), fm::Seg::idx(0)};
      fm::Tx t = s.store().begin("Set");
      t.set(at0, dev::withSidechain(s.store().root().get("tracks").at((size_t)at).get("fx").at(0), first));
      t.commit();
    }
    ids.push_back({ty, s.tracks[(size_t)at].fx[0].id});
    watch[ids.back().second] = ty;
  }
  // the Mixer's live signs: what the effects that do not turn the sound down say they do (song::signAmount)
  const char* signTypes[] = {"clip", "drive", "sat", "delay", "tdelay", "bdelay", "vdelay", "etape", "reverb", "hall", "conv", "clouds", "blur", "eq"};
  std::vector<std::pair<std::string, std::string>> signIds;
  for (const char* ty : signTypes) {
    int at = -1;
    s.addAudioClip(-1, lb, 0, ty, &at);
    const ui::FxInfo* fi = ui::fxInfo(ty);
    if (at < 0 || !fi) { need(false, std::string(ty) + ": a track with the effect"); continue; }
    if (std::string(ty) == "eq") {  // a band that reacts: 6 dB down above -30 dB
      fm::Value v;
      fm::json::read(R"({"id":"x","type":"eq","on":true,"p":{"out":0,"bands":[{"t":"peaking","f":400,"g":3,"q":1,"on":true,"sl":12,"pl":"st"},)"
                     R"({"t":"peaking","f":1000,"g":0,"q":1,"on":true,"sl":12,"pl":"st","dyn":true,"dr":-6,"th":-30}]}})", v, err);
      s.insertFx(at, v);
      need(song::eqReacts(s.fxValue(at, 0)), "eq: a band with Dynamic on makes the Pro EQ one that reacts");
    } else s.addFx(at, ty, fi->defaults);
    signIds.push_back({ty, s.tracks[(size_t)at].fx[0].id});
    watch[signIds.back().second] = ty;
  }
  // curves and steps that move the sound without turning it down: how far (song::signType)
  std::vector<std::pair<std::string, std::string>> moveIds;
  for (const char* fxs : {R"({"id":"x","type":"shaper","on":true,"p":{"tgt":"filter","rsync":"1/4","pts":[{"x":0,"y":1,"c":0},{"x":1,"y":0,"c":0}]}})",
                          R"({"id":"x","type":"shaper","on":true,"p":{"tgt":"pan","rsync":"1/4","pts":[{"x":0,"y":1,"c":0},{"x":1,"y":0,"c":0}]}})",
                          R"({"id":"x","type":"ftms","on":true,"p":{"cyc":"1/4","on_flt":true,"pts_flt":[{"x":0,"y":1,"c":0},{"x":1,"y":0.2,"c":0}]}})",
                          R"({"id":"x","type":"ftsf","on":true,"p":{"mix":100,"steps":[{"t":0,"a":0.6},{"t":1,"a":0.6},{"t":2,"a":0.6},{"t":4,"a":0.6}]}})"}) {
    fm::Value v;
    int at = -1;
    s.addAudioClip(-1, lb, 0, "moves", &at);
    if (at < 0 || !fm::json::read(fxs, v, err)) { need(false, "a track with a curve"); continue; }
    s.insertFx(at, v);
    const std::string ty = song::signType(s.fxValue(at, 0));
    need(song::signOf(ty) == song::Sign::Shape, ty + ": it shapes the sound");
    moveIds.push_back({ty, s.tracks[(size_t)at].fx[0].id});
    watch[moveIds.back().second] = ty;
  }
  std::vector<std::pair<std::string, std::string>> faintIds;  // the same on a sound too faint to matter: no sign
  for (const char* ty : {"clip", "drive", "delay", "comp"}) {
    int at = -1;
    s.addAudioClip(-1, fb, 0, std::string(ty) + " faint", &at);
    const ui::FxInfo* fi = ui::fxInfo(ty);
    if (at < 0 || !fi) continue;
    s.addFx(at, ty, fi->defaults);
    faintIds.push_back({ty, s.tracks[(size_t)at].fx[0].id});
    watch[faintIds.back().second] = ty;
  }
  song::useThalamus();
  auto e = song::makeEngine();
  bool done = false, ok = false;
  std::string res;
  e->load(s.sceneJson(48000, dir + "/audio"), dir, [&](bool o, std::string r) { done = true; ok = o; res = r; });
  for (int i = 0; i < 1500 && !done; ++i) { e->poll(); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
  need(done && ok, "the effects load " + (ok ? std::string() : res.substr(0, 200)));
  e->watchReductions(watch);
  e->play(0);
  std::unordered_map<std::string, float> most, in, sign;
  std::unordered_map<std::string, song::Engine::Live> live;
  float eqMove = 0;
  for (int i = 0; i < 100; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    e->poll();
    e->reductions(in);
    for (auto& [id, d] : in) most[id] = std::max(most[id], d);
    e->signs(live);
    for (auto& [id, l] : live) {
      sign[id] = std::max(sign[id], l.amount);
      if (watch[id] == "eq") for (float m : l.moves) eqMove = std::min(eqMove, m);
    }
  }
  for (auto& [ty, id] : ids) need(most[id] > 1 && most[id] <= 80, ty + " turns the sound down by " + std::to_string(most[id]) + " dB");
  for (auto& [ty, id] : ids) need(sign[id] > 0.05f && sign[id] <= 1, ty + ": its sign shows " + std::to_string(sign[id]));
  for (auto& [ty, id] : signIds) need(sign[id] > 0.05f && sign[id] <= 1, ty + ": its sign shows " + std::to_string(sign[id]));
  for (auto& [ty, id] : moveIds) need(sign[id] > 0.5f && sign[id] <= 1 && most.count(id) == 0, ty + ": its sign shows " + std::to_string(sign[id]) + ", and it has no reduction");
  for (auto& [ty, id] : faintIds) need(sign[id] < 0.02f, ty + " on a faint sound: no sign (" + std::to_string(sign[id]) + ")");
  need(eqMove < -1 && eqMove >= -6.5f, "eq: the reacting band moves by " + std::to_string(eqMove) + " dB");
  need(in.count(signIds.empty() ? std::string() : signIds[0].second) == 0, "an effect that only shapes has no reduction bar");
  e->stop();
  e.reset();
  std::printf("{\"ok\":%s}\n", bad ? "false" : "true");
  return bad ? 1 : 0;
}
}  // namespace

// Stop is heard at once, also while the same song is being loaded again
int stopCheck(const std::string& path) {
  using Clock = std::chrono::steady_clock;
  fn::song::Song s;
  std::string err, dir = (std::filesystem::temp_directory_path() / "fn-stop-test").string();
  std::filesystem::create_directories(dir);
  if (!s.open(path, err)) { std::printf("{\"ok\":false,\"why\":\"open\"}\n"); return 1; }
  s.writeAudio(dir + "/audio", err);
  fn::song::useThalamus();
  auto e = fn::song::makeEngine();
  const std::string scene = s.sceneJson(48000, dir + "/audio");
  auto until = [&](auto f, double sec) { const auto t = Clock::now(); while (!f() && std::chrono::duration<double>(Clock::now() - t).count() < sec) { e->poll(); std::this_thread::sleep_for(std::chrono::microseconds(100)); } return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); };
  int loads = 0;
  e->load(scene, dir, [&](bool, std::string) { ++loads; });
  until([&] { return loads == 1; }, 60);
  double worst = 0, load = 0;
  bool played = true, stays = true;
  for (int i = 0; i < 5; ++i) {
    e->play(0);
    played &= until([&] { return e->playing(); }, 5) < 5000;
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    const int before = loads;
    const auto t = Clock::now();
    e->load(scene, dir, [&](bool, std::string) { ++loads; });
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    e->stop();
    worst = std::max(worst, until([&] { return !e->playing(); }, 10));
    until([&] { return loads > before; }, 60);
    load = std::max(load, std::chrono::duration<double, std::milli>(Clock::now() - t).count());
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    stays &= !e->playing();
  }
  const bool ok = played && stays && worst < 40;
  std::printf("{\"ok\":%s,\"stopMs\":%.1f,\"loadMs\":%.0f}\n", ok ? "true" : "false", worst, load);
  return ok ? 0 : 1;
}

// a loop played from the pads: the way from a hit to the sound card's callback, with the engine asleep before it. FN_PAD_SONG = a
// loop's folder; without it one of sixteen notes at 120.
int padsCheck(const std::string& path, bool startOnly = false) {
  using Clock = std::chrono::steady_clock;
  using namespace fn::perform;
  auto ms = [](double x) { std::this_thread::sleep_for(std::chrono::duration<double, std::milli>(x)); };
  auto now = [] { return (int64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count(); };
  std::string err, dir = (std::filesystem::temp_directory_path() / "fn-pads-test").string();
  std::filesystem::create_directories(dir);
  bool all = true;
  auto need = [&](bool c, const std::string& w) { std::printf("%s %s\n", c ? "ok  " : "FAIL", w.c_str()); all &= c; };
  std::shared_ptr<const Loop> loop;
  if (const char* f = std::getenv("FN_PAD_SONG")) loop = fn::ctl::readPadSong(f, err);
  else {
    auto m = std::make_shared<Loop>();
    auto a = std::make_shared<Stems>();
    a->rate = 44100; a->frames = 16 * 22050; a->lead = 132; a->seamless = true;
    Sound x;
    for (int i = 0; i < 16; ++i) {
      for (int k = 0; k < 22050; ++k) x.l.push_back((float)(.3 * std::exp(-k / 4000.) * std::sin(k * .0142476 * (4 + i % 4))));
      m->song.slices.push_back({i, 0, 5, 40 + i % 4, (double)i, 1, 1});
    }
    a->stem.push_back(x);
    m->song.len = 16; m->song.bpm = 120; m->name = "made"; m->stems = a; m->stemNames = {"notes"};
    loop = m;
  }
  need(loop != nullptr, "the loop is there " + err);
  if (!loop) return 1;
  fn::song::Song s;
  need(path == "new" ? s.openValue(fn::tpl::builtin("", 120), "Untitled") : s.open(path, err), "the song opens " + err);
  s.writeAudio(dir + "/audio", err);
  fn::song::useThalamus();
  auto e = fn::song::makeEngine();
  bool loaded = false;
  e->load(s.sceneJson(48000, dir + "/audio"), dir, [&](bool, std::string) { loaded = true; });
  for (int i = 0; i < 1200 && !loaded; ++i) { e->poll(); ms(50); }
  need(loaded, "the engine has the song, which stands");
  e->rest(true);
  auto d = std::make_shared<Deck>();
  d->load(loop);
  e->padSong(d);
  auto sleeps = [&] { for (int i = 0; i < 1500 && !thal::resting(); ++i) { e->poll(); ms(10); } return thal::resting(); };
  need(sleeps(), "the engine rests");
  auto comes = [&] { const auto t = Clock::now(); while (d->beat() <= 0 && Clock::now() - t < std::chrono::seconds(3)) ms(.5); return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); };
  d->play(true);
  const double woke = comes();
  need(woke < 120, "Play sounds after " + std::to_string((int)woke) + " ms, out of the rest");
  if (startOnly) {   // --starts: it loads, wakes and goes on playing. For a shared build machine, too slow to judge the tempo
    const double b = d->beat();
    for (int i = 0; i < 50; ++i) { d->tick(); ms(10); }
    need(d->beat() > b, "and it goes on playing");
    d->play(false);
    return all ? 0 : 1;
  }
  // learn: one pad on every beat
  const double fpb = 60. / loop->song.bpm;
  auto along = [&](double beats, double& late, int& sent) {
    const double from = std::ceil(d->beat() + .5);
    std::vector<Deck::Heard> got;
    std::vector<double> at;
    for (double b = from; b < from + beats; ++b) {
      while (d->beat() < b) ms(.5);
      const int pad = (int)b % 4;
      const auto t = Clock::now();
      const size_t was = got.size();
      d->hit(pad, 1, now());
      ++sent;
      while (got.size() == was && Clock::now() - t < std::chrono::milliseconds(300)) { d->tick(); for (auto& h : d->heard()) got.push_back(h); ms(.5); }
      late = std::max(late, std::chrono::duration<double, std::milli>(Clock::now() - t).count());
    }
    return got;
  };
  double late = 0;
  int sent = 0;
  const double b0 = d->beat();
  const auto t0 = Clock::now();
  const double laps = loop->song.len;
  auto got = along(laps, late, sent);
  const double went = d->beat() - b0, want = std::chrono::duration<double>(Clock::now() - t0).count() / fpb;
  need(std::fabs(went - want) < .4, "Learn: the loop runs at its tempo (" + std::to_string(went) + " of " + std::to_string(want) + " beats)");
  need((int)got.size() == sent && !d->lost(), "every hit arrives (" + std::to_string(got.size()) + " of " + std::to_string(sent) + "), the slowest after " + std::to_string((int)late) + " ms");
  d->learn(false);
  need(!d->learned().shapes.empty(), "it has learned the pads");
  ms(100);
  late = 0; sent = 0;
  got = along(8, late, sent);
  int plays = 0;
  for (auto& h : got) plays += h.slice >= 0;
  {  // "Your playing" that listens to the pads: hits move it while its track is worked out (the song plays), and it is calm again after them
    const std::string key = "t:" + s.tracks[0].id + ":vol";
    need(s.editTrack(0, "Your playing", [&](fm::Value& t) { fm::Value m; std::string bad; fm::json::read(R"([{"id":"hp","type":"hands","p":{"sm":30,"amt":1,"pads":true},"routes":[{"pid":")" + key + R"(","d":0.5}]}])", m, bad); t = fm::objWith(t, fm::key("mods"), m); return true; }), "a track has Your playing");
    e->setAuto(s.autoListJson());
    ms(100);
    e->play(0);
    ms(400);
    const auto w = al::modWatch(fn::song::handsWatch(key, "hp"), true);
    const double calm = w->v[5].load();
    for (int i = 0; i < 12; ++i) { d->hit(60, 1, now()); ms(60); }
    const double wild = w->v[5].load(), high = w->v[2].load(), rest = w->v[6].load();
    need(calm < .02 && wild > .2 && high > .9 && rest < 300, "Your playing hears the pads (" + std::to_string(calm) + " to " + std::to_string(wild) + ", " + std::to_string((int)rest) + " ms ago)");
    ms(6000);
    need(w->v[5].load() < wild / 3, "and their end (" + std::to_string(w->v[5].load()) + ")");
    e->stop();
    d->heard();
    // a take: what they did becomes the knob's lane, and an export does the same. The track holds a steady tone
    std::vector<float> tone(48000 * 9);
    for (size_t i = 0; i < tone.size(); ++i) tone[i] = (float)(.3 * std::sin(i * .0785398163));
    std::string err2;
    const std::string buf = s.addRecording(tone, tone, 48000, err2);
    int at0 = -1;
    const std::string clip = s.addAudioClip(-1, buf, 0, "Tone", &at0);
    const std::string vol = at0 >= 0 ? "t:" + s.tracks[(size_t)at0].id + ":vol" : "";
    need(!clip.empty() && s.editTrack(at0, "Your playing", [&](fm::Value& t) { fm::Value m; std::string bad; fm::json::read(R"([{"id":"hq","type":"hands","p":{"sm":30,"amt":1,"pads":true},"routes":[{"pid":")" + vol + R"(","d":-0.5}]}])", m, bad); t = fm::objWith(t, fm::key("mods"), m); return true; }), "a track with a tone has it, too");
    s.writeAudio(dir + "/audio", err2);
    loaded = false;
    e->load(s.sceneJson(48000, dir + "/audio"), dir, [&](bool, std::string) { loaded = true; });
    for (int i = 0; i < 1200 && !loaded; ++i) { e->poll(); ms(50); }
    e->setAuto(s.autoListJson());
    ms(200);
    fn::song::PadMoves moves;
    const auto w2 = al::modWatch(fn::song::handsWatch(vol, "hq"), false);
    const al::ModTape* tape = w2 ? w2->tape.load() : nullptr;
    need(tape != nullptr, "the engine keeps its moves");
    if (!tape) return 1;
    uint64_t from = tape->w.load();
    e->play(0);
    ms(300);
    moves.start(s, 0);
    for (int i = 0; i < 10; ++i) { d->hit(60, .5 + .05 * i, now()); for (int k = 0; k < 8; ++k) { ms(15); moves.look(s, e->heardBeat(0)); } }
    for (int k = 0; k < 250; ++k) { ms(10); moves.look(s, e->heardBeat(0)); }
    e->stop();
    const double knob = fn::song::findKnob(s.value().get("tracks"), vol).base();
    const int kept = moves.keep(s, {}, false);
    const auto lane = s.pauto[vol];
    al::ModTape::Move mv;
    double off = 0, low = 1; int seen = 0;
    while (tape->read(from, mv)) { ++seen; low = std::min(low, mv.v); if (mv.kind == al::ModTape::GOES) off = std::max(off, std::fabs(fn::song::ptsAt(lane, mv.b, 0) - mv.v)); }
    need(kept == 2 && seen > 20 && low < knob - .2 && off < .01, "the lane is where the knob was (" + std::to_string(seen) + " moves, " + std::to_string(lane.size()) + " dots, at most " + std::to_string(off) + " off, from " + std::to_string(knob) + " down to " + std::to_string(low) + ")");
    need(s.undoLabel() == "Record automation", "one undo step");
    auto out = [&](const std::string& name) {
      fn::song::Engine::BounceJob j;
      j.scene = s.sceneJson(48000, dir + "/audio"); j.autoList = s.autoListJson(); j.out = dir + "/" + name; j.from = 0; j.to = 12; j.rate = 48000;
      bool done = false, ok = false;
      e->bounce(j, dir, [&](bool o, std::string t) { done = true; ok = o; if (!o) std::printf("bounce: %s\n", t.c_str()); });
      for (int i = 0; i < 3000 && !done; ++i) { e->poll(); ms(10); }
      fn::files::Pcm p; std::string bad;
      if (ok) fn::files::readAudio(j.out, p, bad);
      return p.L;
    };
    const auto moved = out("moved.wav");
    s.undo(); while (s.pauto.count(vol) && !s.pauto[vol].empty() && s.undo()) {}
    const auto still = out("still.wav");
    double worst = 0, deep = 0; int windows = 0;
    const double beat = s.bpm / 60. / 48000;
    for (size_t i = 0; i + 960 <= std::min(moved.size(), still.size()) && i < 48000 * 5; i += 960) {
      double a = 0, b = 0;
      for (size_t k = i; k < i + 960; ++k) { a += moved[k] * moved[k]; b += still[k] * still[k]; }
      if (b < 1e-4) continue;
      const double got = 10 * std::log10(a / b), want = fn::song::taperDb(fn::song::ptsAt(lane, (i + 480) * beat, knob)) - fn::song::taperDb(knob);
      if (std::fabs(fn::song::ptsAt(lane, i * beat, knob) - fn::song::ptsAt(lane, (i + 960) * beat, knob)) > .02) continue;   // in the middle of a fast move
      worst = std::max(worst, std::fabs(got - want)); deep = std::min(deep, got); ++windows;
    }
    need(windows > 100 && deep < -3 && worst < .5, "the export does what was heard (" + std::to_string(windows) + " places, down to " + std::to_string(deep) + " dB, at most " + std::to_string(worst) + " dB off)");
  }
  need(plays == sent, "Perform: every pad plays its part (" + std::to_string(plays) + " of " + std::to_string(sent) + "), the slowest after " + std::to_string((int)late) + " ms");
  d->play(false);
  ms(200);
  need(!d->active(), "Stop: it ends");
  need(sleeps(), "and the engine rests again");
  const double was = d->beat();
  d->play(true);
  ms(300);
  need(d->beat() > 0 && d->beat() < was, "Play again: from the first beat");
  d->play(false);
  ms(100);
  e->padSong(nullptr);
  ms(100);
  return all ? 0 : 1;
}

// a dial while the same song is made anew: the Master to nothing, straight into the sound that plays, and it stays when the new one takes over
int dialCheck(const std::string& path) {
  using Clock = std::chrono::steady_clock;
  auto msSince = [](Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); };
  fn::song::Song s;
  std::string err, dir = (std::filesystem::temp_directory_path() / "fn-dial-test").string();
  std::filesystem::create_directories(dir);
  if (!s.open(path, err)) { std::printf("{\"ok\":false,\"why\":\"open\"}\n"); return 1; }
  s.writeAudio(dir + "/audio", err);
  fn::song::useThalamus();
  auto e = fn::song::makeEngine();
  const fm::Value scene = s.sceneLive(48000, dir + "/audio");
  float peak = 0;
  std::vector<std::pair<std::string, fn::song::Meter>> m;
  auto look = [&] { e->poll(); if (e->meters(m)) for (auto& [id, v] : m) if (id == "@master") peak = std::max(v.l, v.r); std::this_thread::sleep_for(std::chrono::milliseconds(1)); };
  int loads = 0, waited = 0;
  auto made = [&](bool fresh, int i) { e->loadScene(scene, dir + "/" + std::to_string(i), fresh, [&](bool ok, std::string) { loads += ok; }); };
  auto until = [&](auto f, double ms) { const auto t = Clock::now(); while (!f() && msSince(t) < ms) look(); return msSince(t); };
  made(true, 0);
  until([&] { return loads == 1; }, 60000);
  e->play(0);
  bool sounds = true, stays = true;
  double worstCall = 0, worstQuiet = 0, load = 0;
  for (int i = 1; i <= 5; ++i) {
    e->params("[{\"n\":\"@master\",\"k\":\"gain\",\"v\":1}]");
    sounds &= until([&] { return peak > 0.01f; }, 5000) < 5000;
    const int before = loads;
    const auto t = Clock::now();
    made(false, i);
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    const auto d = Clock::now();
    e->params("[{\"n\":\"@master\",\"k\":\"gain\",\"v\":0}]");
    worstCall = std::max(worstCall, msSince(d));
    waited += loads == before;
    until([&] { return peak < 0.001f; }, 5000);
    worstQuiet = std::max(worstQuiet, msSince(d));
    until([&] { return loads > before; }, 60000);
    load = std::max(load, msSince(t));
    const auto after = Clock::now();
    while (msSince(after) < 300) { look(); stays &= msSince(after) < 100 || peak < 0.001f; }
  }
  const bool ok = sounds && stays && waited == 5 && worstCall < 20 && loads == 6;
  std::printf("{\"ok\":%s,\"callMs\":%.2f,\"meterQuietMs\":%.1f,\"loadMs\":%.0f,\"sounds\":%s,\"stays\":%s}\n", ok ? "true" : "false", worstCall, worstQuiet, load, sounds ? "true" : "false", stays ? "true" : "false");
  return ok ? 0 : 1;
}

int main(int argc, char** argv) {
  {
    int code = 0;
    if (fn::song::pluginScannerChild(argc, argv, code)) return code;
  }
  if (argc > 2 && std::string(argv[1]) == "--plugin-lanes") return pluginLanes(argv[0], argv[2]);
  if (argc > 2 && (std::string(argv[1]) == "--ara" || std::string(argv[1]) == "--ara-again")) return araCheck(argv[0], argv[2], std::string(argv[1]) == "--ara-again");
  if (argc > 2 && std::string(argv[1]) == "--plugins-apart") return pluginsApart(argv[0], argv[2]);
  if (argc > 2 && std::string(argv[1]) == "--plugins") return pluginsCheck(argv[0], argv[2]);
  if (argc > 1 && std::string(argv[1]) == "--reductions") return reductionsCheck();
  if (argc > 2 && std::string(argv[1]) == "--pads") return padsCheck(argv[2]);
  if (argc > 2 && std::string(argv[1]) == "--starts") return padsCheck(argv[2], true);
  if (argc > 2 && std::string(argv[1]) == "--stop") return stopCheck(argv[2]);
  if (argc > 2 && std::string(argv[1]) == "--dials") return dialCheck(argv[2]);
  if (argc < 2) { std::fprintf(stderr, "usage: fortuan_native_play_test <song> [seconds]\n"); return 2; }
  const double secs = argc > 2 ? std::atof(argv[2]) : 2;
  fn::song::Song s;
  std::string err;
  if (!s.open(argv[1], err)) { std::printf("{\"ok\":false,\"why\":\"open: %s\"}\n", err.c_str()); return 1; }
  std::string dir = (std::filesystem::temp_directory_path() / "fn-play-test").string();
  std::filesystem::create_directories(dir);
  int audio = s.writeAudio(dir + "/audio", err);
  fn::song::useThalamus();
  auto e = fn::song::makeEngine();
  bool done = false, ok = false;
  std::string res;
  e->load(s.sceneJson(48000, dir + "/audio"), dir, [&](bool o, std::string r) { done = true; ok = o; res = r; });
  for (int i = 0; i < 600 && !done; ++i) { e->poll(); std::this_thread::sleep_for(std::chrono::milliseconds(50)); }
  std::string why;
  auto need = [&](bool c, const char* w) { if (!c) why += std::string(why.empty() ? "" : "; ") + w; };
  const std::string loaded = res;  // the whole song; the parts below load others
  need(done && ok, "the scene loads");
  e->scopes(true);  // as while the Mixer is open
  e->loudness(true, true);  // and while its levels show LUFS or True peak
  int measured = 0, wrongPeak = 0, stale = 0;
  float loudM = -70, loudS = -70;
  int pictures = 0, repeated = 0, blank = 0, masterPics = 0;
  std::unordered_map<std::string, std::vector<int8_t>> seen;
  e->play(0);
  auto t0 = std::chrono::steady_clock::now();
  int meterLines = 0, known = 0;
  std::vector<std::pair<std::string, fn::song::Meter>> m;
  float loudest = 0;
  while (std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() < secs) {
    std::this_thread::sleep_for(std::chrono::milliseconds(16));
    if (e->meters(m)) {
      ++meterLines;
      known = 0;
      for (auto& [id, v] : m) {
        for (auto& t : s.tracks) if (t.id == id) { ++known; break; }
        loudest = std::max(loudest, std::max(v.l, v.r));
        if (id != "@master") {
          measured += v.lufsM > -60;
          loudM = std::max(loudM, v.lufsM);
          loudS = std::max(loudS, v.lufsS);
          wrongPeak += v.tp > 2.2f * std::max({v.l, v.r, 0.05f});  // (a line's true peak comes six samples later than its peak)
        }
        auto& was = seen[id];
        if (std::max(v.l, v.r) < 1e-4f) was.clear();  // silent: its picture ends too (song::ScopeHold), the next comes up to two lines after the sound
        if (v.scope.empty()) blank += !was.empty() && std::max(v.l, v.r) > 0.01f;
        else { ++pictures; repeated += v.scope == was; masterPics += id == "@master"; was = v.scope; }
      }
    }
  }
  e->scopes(false);
  e->loudness(false, false);
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  e->meters(m);
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  if (e->meters(m)) for (auto& [id, v] : m) stale += id != "@master" && (v.tp > 0 || v.lufsM > -70);
  std::printf("LUFS of the tracks: %d readings, the loudest %.1f fast, %.1f slow\n", measured, loudM, loudS);
  need(measured > 0 && loudM > -50 && loudM < 6 && loudS > -60, "the tracks send their loudness while it is asked for");
  need(wrongPeak == 0, "a track's true peak belongs to its peak");
  need(stale == 0, "and nothing of it once nobody asks");
  const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  const double beat = e->beat(t), want = t * s.bpm / 60;
  need(e->playing(), "it plays");
  {  // the picture waits for the ear: late() is what lies between the engine's beat and the heard one
    const double late = e->late(), ahead = e->beat(t) - e->heardBeat(0);
    std::printf("heard %.1f ms after the engine, by its own count %.1f ms\n", late * 1000, ahead * 60 / s.bpm * 1000);
    need(late > 0 && std::fabs(ahead * 60 / s.bpm - late) < 0.012, "late() is the output's delay");
  }
  need(pictures > 0 && masterPics > 0, "the tracks and the Master send stereo pictures");
  need(blank == 0, "no channel's stereo picture goes blank while it sounds");
  std::printf("stereo pictures: %d, %d of them held between two of the engine's, %d blank\n", pictures, repeated, blank);
  // task SPB: look-ahead runs, and the tracks named live are the ones the device's own buffer plays
  {
    auto num = [&](const std::string& st, const char* k) { size_t i = st.find(k); return i == std::string::npos ? -1.0 : std::atof(st.c_str() + i + std::strlen(k)); };
    std::string st = e->statusJson();
    need(st.find("\"state\":\"run\"") != std::string::npos, "look-ahead is on while playing");
    need(num(st, "\"liveNodes\":") == 0, "no track is live until one is named");
    std::string id;
    for (auto& t : s.tracks) if (!t.bus && !t.clips.empty()) { id = t.id; break; }
    e->liveTracks({id, id});
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    need(num(e->statusJson(), "\"liveNodes\":") >= 1, "the selected track moves to the short buffer while playing");
    need(e->liveSent == 1, "the list is sent once");
    e->liveTracks({id});
    need(e->liveSent == 1, "the same list is not sent again");
    e->liveTracks({});
    std::this_thread::sleep_for(std::chrono::milliseconds(700));
    need(num(e->statusJson(), "\"liveNodes\":") == 0, "it goes back when nothing is live");
  }
  // the clip launcher: a slot takes over on its beat, sounds while the song's own clips are silent, and hands the track back
  {
    int ti = -1;
    for (size_t i = 0; i < s.tracks.size() && ti < 0; ++i)
      if (!s.tracks[i].bus && !s.tracks[i].mute) for (auto& c : s.tracks[i].clips) if (c.midi && c.notes.size() > 3 && c.len >= 4) { ti = (int)i; break; }
    if (ti >= 0) {
      const std::string tid = s.tracks[ti].id;
      std::string from;
      for (auto& c : s.tracks[ti].clips) if (c.midi && c.notes.size() > 3 && c.len >= 4) { from = c.id; break; }
      auto num = [&](const char* k) { std::string st = e->statusJson(); size_t l = st.find("\"launch\":{"); l = l == std::string::npos ? l : st.find(k, l); return l == std::string::npos ? -1.0 : std::atof(st.c_str() + l + std::strlen(k)); };
      const std::string sc = s.addScene("Launch check");
      s.slotFromClip(from, sc, false);
      s.setQuant(-1);  // the next beat
      fn::song::Launcher L;
      L.bind(&s, e.get());
      L.transport = true;
      e->play(0);
      auto t1 = std::chrono::steady_clock::now();
      auto now = [&] { return e->beat(std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count()); };
      auto run = [&](double seconds, const std::function<bool()>& until) {
        t1 = std::chrono::steady_clock::now();
        float top = 0;
        while (std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count() < seconds && !(until && until())) {
          std::this_thread::sleep_for(std::chrono::milliseconds(8));
          e->poll();
          L.update(now());
          if (e->meters(m)) for (auto& [id, v] : m) if (id == tid) top = std::max(top, std::max(v.l, v.r));
        }
        return top;
      };
      run(0.3, nullptr);
      const double refused = num("\"refused\":");
      need(refused >= 0, "the engine counts launches");
      need(L.launch(tid, sc, now()), "a slot launches");
      need(!e->takeReload(), "the engine takes the launch while playing");
      run(3, [&] { const auto* st = L.state(tid); return st && st->playing == sc; });
      need(L.state(tid) && L.state(tid)->playing == sc, "it plays from its beat");
      const float loud = run(60 / s.bpm * std::min(16.0, s.ses.slot(tid, sc)->len), nullptr);
      need(loud > 0.001f, "the launched clip sounds");
      need(num("\"refused\":") == refused && !e->takeReload(), "no launch is refused");
      L.stop(tid, now());
      run(3, [&] { const auto* st = L.state(tid); return st && st->playing.empty(); });
      L.back(tid, now());
      run(3, [&] { return !L.state(tid); });
      need(!L.state(tid), "the track goes back to the song");
      // an audio slot: a tone, whose own clip lies far behind the playhead
      std::vector<float> tone(48000);
      for (size_t i = 0; i < tone.size(); ++i) tone[i] = 0.4f * std::sin(float(i) * 0.0576f);
      std::string aerr;
      int at = -1;
      const std::string buf = s.addAudio(tone, tone, 48000, aerr), clip = buf.empty() ? "" : s.addAudioClip(-1, buf, 400, "Tone", &at);
      need(!clip.empty() && at >= 0, "an audio clip for the launcher");
      if (!clip.empty() && at >= 0) {
        const std::string aid = s.tracks[at].id;
        need(s.slotFromClip(clip, sc, false), "an audio clip goes into a slot");
        e->stop();
        done = false;
        s.writeAudio(dir + "/audio", aerr);
        e->load(s.sceneJson(48000, dir + "/audio"), dir, [&](bool o, std::string r) { done = true; ok = o; res = r; });
        for (int i = 0; i < 200 && !done; ++i) { e->poll(); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
        need(done && ok, "the scene with the audio track loads");
        L.bind(&s, e.get());
        L.transport = true;
        e->play(0);
        float heard = 0;
        auto listen = [&](double seconds) {
          auto a = std::chrono::steady_clock::now();
          heard = 0;
          while (std::chrono::duration<double>(std::chrono::steady_clock::now() - a).count() < seconds) {
            std::this_thread::sleep_for(std::chrono::milliseconds(8));
            e->poll();
            L.update(now());
            if (e->meters(m)) for (auto& [id, v] : m) if (id == aid) heard = std::max(heard, std::max(v.l, v.r));
          }
        };
        listen(0.3);
        need(heard < 0.001f, "the audio track is silent before the launch");
        L.launch(aid, sc, now());
        listen(1.5);
        need(!e->takeReload(), "an audio slot is not refused");
        need(heard > 0.05f, "the launched audio clip sounds");
        L.back(aid, now());
        // a Live page of one bar with the tone in its second half: it loops, sounds there and is silent before
        e->stop();
        L.reset();
        L.transport = false;
        need(s.copyToLive({clip}) == 1, "the tone goes to the Live page");
        s.showLive(true);
        s.setLiveBars(1);
        const std::string onPage = s.tracks[at].clips.empty() ? "" : s.tracks[at].clips[0].id;
        need(!onPage.empty() && s.setClipEdges(onPage, 2, 6, false), "it is on the page");
        done = false;
        e->load(s.sceneJson(48000, dir + "/audio"), dir, [&](bool o, std::string r) { done = true; ok = o; res = r; });
        for (int i = 0; i < 200 && !done; ++i) { e->poll(); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
        need(done && ok, "the Live page loads");
        e->setLoop(true, 0, s.liveBeats());
        e->play(0);
        float early = 0, late = 0;
        int passes = 0;
        double was = 0;
        auto t1 = std::chrono::steady_clock::now();
        while (std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count() < 2.5 * 4 * 60 / s.bpm) {
          std::this_thread::sleep_for(std::chrono::milliseconds(8));
          e->poll();
          const double b = now();
          if (b < was - 1) ++passes;
          was = b;
          if (e->meters(m)) for (auto& [id, v] : m) if (id == aid) {
            if (b > 1 && b < 1.8) early = std::max(early, std::max(v.l, v.r));
            if (b > 2.4 && b < 3.8) late = std::max(late, std::max(v.l, v.r));
          }
        }
        need(passes == 2, "the Live page loops");
        need(late > 0.05f && early < late * 0.25f, "its clip sounds at its place on the page");
        s.showLive(false);
        e->setLoop(false, 0, 0);
      }
    }
  }
  const double cpu = e->engineLoad();
  need(cpu > 0 && cpu < 1000, "the engine's load is measured");
  need(std::fabs(beat - want) < 0.25 * want + 0.5, "the playhead moves at the song's tempo");
  need(meterLines >= 10, "meter lines come");
  need(known >= (int)s.tracks.size() / 2, "the meters name the song's tracks");
  e->stop();
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  // stage 7b: a warped audio clip is rendered by the engine's warp job (Beats), then plays from that render
  int warped = 0;
  double warpMs = 0;
  std::vector<std::string> waves;  // the ids first: every edit makes the tracks and clips new
  for (auto& tr : s.tracks)
    for (auto& c : tr.clips)
      if (!c.midi) waves.push_back(c.id);
  {
    for (const std::string& id : waves) {
      if (warped) break;
      if (!s.setWarp(id, true, nullptr, false) || !s.setWarpMode(id, "beats")) continue;
      int a, b;
      s.findClip(id, a, b);
      std::string key, raw = dir + "/w.raw", wav = dir + "/w.wav";
      std::string job = s.warpJob(s.tracks[a].clips[b], dir + "/audio", raw, key);
      if (job.empty()) continue;
      auto w0 = std::chrono::steady_clock::now();
      std::string r = e->runJob(job);
      warpMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - w0).count();
      double secs = std::strtod(key.c_str() + key.rfind(',') + 1, nullptr);
      auto au = s.audio.find(s.tracks[a].clips[b].buf);
      bool okw = r.find("\"ok\":true") != std::string::npos && fn::song::Song::warpRawToWav(raw, wav, secs, au != s.audio.end() ? (int)std::lround(au->second.sr) : 48000);
      need(okw, "the engine renders a warped clip (Beats)");
      if (!okw) std::fprintf(stderr, "warp job: %s\n%s\n", job.c_str(), r.c_str());
      s.warpWav[id] = wav;
      need(s.sceneJson(48000, dir + "/audio").find(wav) != std::string::npos, "the warped clip plays from its render");
      warped = 1;
    }
  }
  need(warped == 1 || audio == 0, "an audio clip was warped");
  // task NTE: the note editor's wave ghost: one clip rendered in the background while the song stands; play never waits for it
  {
    int bt = -1, bc = -1;
    for (int i = 0; i < (int)s.tracks.size() && bt < 0; ++i)
      for (int k = 0; k < (int)s.tracks[i].clips.size(); ++k)
        if (s.tracks[i].clips[k].midi && !s.tracks[i].clips[k].notes.empty() && !s.clipScene(i, k, 48000, "").empty()) { bt = i; bc = k; break; }
    need(bt >= 0, "a clip to render alone");
    if (bt >= 0) {
      const fn::song::Clip& c = s.tracks[bt].clips[bc];
      fn::song::Engine::BounceJob j;
      j.scene = s.clipScene(bt, bc, 48000, "");
      j.out = dir + "/ghost.wav";
      j.from = c.start;
      j.to = c.start + c.len;
      j.background = true;
      bool said = false, good = false;
      std::string what;
      auto go = [&] { said = good = false; e->bounce(j, dir, [&](bool o, std::string r) { said = true; good = o; what = r; }); };
      auto wait = [&] { for (int i = 0; i < 1000 && !said; ++i) { e->poll(); std::this_thread::sleep_for(std::chrono::milliseconds(10)); } };
      go();
      wait();
      need(good && what.find("\"peak\":0,") == std::string::npos, "the clip alone is rendered and sounds");
      if (!good) std::fprintf(stderr, "ghost: %s\n", what.c_str());
      j.to = c.start + 4000;  // a long one: play comes in the middle
      go();
      std::this_thread::sleep_for(std::chrono::milliseconds(150));
      e->play(4);
      const auto p0 = std::chrono::steady_clock::now();
      while (!e->playing() && std::chrono::steady_clock::now() - p0 < std::chrono::seconds(3)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
      const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - p0).count();
      wait();
      e->stop();
      std::this_thread::sleep_for(std::chrono::milliseconds(200));
      e->play(4);
      const auto p1 = std::chrono::steady_clock::now();
      while (!e->playing() && std::chrono::steady_clock::now() - p1 < std::chrono::seconds(3)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
      const double ms1 = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - p1).count();
      need(e->playing() && ms < 100, "play starts at once and cancels it");
      need(said && !good, "the cancelled render says so");
      std::fprintf(stderr, "ghost: play after %.1f ms (%.1f without one), %s\n", ms, ms1, what.c_str());
      go();
      wait();
      need(!good && e->playing(), "while the song plays it is refused, and the song goes on");
      e->stop();
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
  }
#if defined(__linux__)
  // task NTE: the Sing window's microphone. The null device's input plays an A (440 Hz): heard, in blocks with the song's beat
  {
    setenv("AL_NULL_INPUT_TONE", "440", 1);
    std::vector<float> x;
    std::vector<fn::song::Engine::HearBlock> b;
    auto hear = [&](bool on) {
      bool said = false, good = false;
      e->hear(on, "", [&](bool o, std::string) { said = true; good = o; });
      for (int i = 0; i < 100 && !said; ++i) { e->poll(); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
      return good;
    };
    need(hear(true), "the microphone opens");
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    double rate = e->hearTake(x, b);
    need(rate == 48000 && x.size() > 4000 && !b.empty() && b.back().beat != b.back().beat, "it is heard while the song stands still, without a beat");
    e->play(8);
    const auto p0 = std::chrono::steady_clock::now();
    std::this_thread::sleep_for(std::chrono::milliseconds(600));
    x.clear(); b.clear();
    e->hearTake(x, b);
    const double now = 8 + std::chrono::duration<double>(std::chrono::steady_clock::now() - p0).count() * s.bpm / 60;
    size_t n = 0;
    for (auto& k : b) n += (size_t)k.frames;
    need(n == x.size() && b.back().beat > 8 && std::fabs(b.back().beat - now) < 0.6, "while it plays each block carries the song's beat");
    if (n != x.size() || !(std::fabs(b.back().beat - now) < 0.6)) std::fprintf(stderr, "hear: beat %.3f, expected about %.3f\n", b.back().beat, now);
    fn::pr::Sing v;
    int heard = -1;
    v.onSound = [&](int p, float, bool on) { if (on) heard = p; };
    v.start(rate);
    size_t at = 0;
    for (auto& k : b) { v.feed(x.data() + at, k.frames, k.beat); at += (size_t)k.frames; }
    need(heard == 69, "Sing hears the A");
    e->stop();
    hear(false);
    x.clear(); b.clear();
    e->hearTake(x, b);
    x.clear();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    e->hearTake(x, b);
    need(x.empty(), "and it closes again");
    unsetenv("AL_NULL_INPUT_TONE");
  }
#endif
  std::printf("{\"ok\":%s,\"why\":\"%s\",\"engine\":\"%s\",\"beat\":%.3f,\"expected\":%.3f,\"meterLines\":%d,\"tracksMetered\":%d,"
              "\"loudest\":%.4f,\"cpu\":%.1f,\"audioFiles\":%d,\"warpRenderMs\":%.0f,\"load\":%s}\n",
              why.empty() ? "true" : "false", why.c_str(), e->name().c_str(), beat, want, meterLines, known, loudest, cpu, audio, warpMs,
              loaded.empty() ? "null" : ("{" + loaded + "}").c_str());
  e.reset();
  return why.empty() ? 0 : 1;
}
