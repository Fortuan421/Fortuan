// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NUI stage 12): controller hub, generic MIDI, MIDI learn, the virtual MIDI system (see hub.h).
#include "ctl/hub.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <regex>
#include <set>
#include <utility>

#include "ctl/direct.h"
#include "ctl/grid.h"
#include "ctl/mackie.h"
#include "ctl/push1.h"
#include "ctl/song_pads.h"
#include "ctl/push_map.h"
#include "ctl/ump.h"
#include "frame/store.h"
#include "engine/core/key_magnet.h"

namespace fn::ctl {

// ---------------------------------------------------------------- port names
static std::string lower(std::string s) {
  for (auto& c : s) c = (char)std::tolower((unsigned char)c);
  return s;
}

bool isPush1(const std::string& portName) {
  const std::string n = lower(portName);
  if (n.find("ableton push") == std::string::npos && n.rfind("push", 0) != 0) return false;
  if (std::regex_search(n, std::regex("push\\s*[23]\\b"))) return false;
  if (n.find("user") != std::string::npos) return false;
  if (std::regex_search(n, std::regex("^midiin\\d"))) return false;
  return n.find("push") != std::string::npos;
}

bool isVirtualPort(const MidiPort& p) {
  if (p.isVirtual) return true;
  if (p.id == "in:fortuan-bridge") return false;  // the DAW Fortuan sits in: listed only while it is there, and then on
  const std::string n = lower(p.name), m = lower(p.maker);
  if (m.find("apple") != std::string::npos) return true;  // IAC, Network Session
  for (const char* k : {"iac", "network session", "loopmidi", "to cubase", "fortuan", "virtual", "midi through", "bus "})
    if (n.find(k) != std::string::npos) return true;
  return false;
}

// a device's name: the port name without "Live Port"/"MIDI In"/"Out" endings, so the input and output pair up
static std::string devName(const std::string& port) {
  // Windows numbers a box's further ports: "MIDIIN2 (LPX MIDI)" and "MIDIOUT2 (LPX MIDI)" are one device
  std::string n = std::regex_replace(port, std::regex("^MIDIOUT(\\d+)", std::regex::icase), "MIDIIN$1");
  for (const char* tail : {" MIDI In", " MIDI Out", " In", " Out", " Input", " Output"}) {
    const size_t L = std::char_traits<char>::length(tail);
    if (n.size() > L && n.compare(n.size() - L, L, tail) == 0) n.resize(n.size() - L);
  }
  return n;
}

// the thing the port belongs to: "MIDIIN2 (KeyLab 61)", "KeyLab 61 DAW" and "KeyLab 61 MIDI 1" are one keyboard
static std::string boxName(const std::string& dev) {
  static const std::regex win("^MIDIIN\\d+ \\((.*)\\)$", std::regex::icase), tail("[ :_-]+((midi|port|daw|incontrol|mcu|hui|mcu/hui|ctrl|din|ext|main)( ?\\d)?|(daw|midi) (in|out|port))$", std::regex::icase);
  std::string n = std::regex_replace(dev, win, "$1"), was;
  do { was = n; n = std::regex_replace(n, tail, ""); } while (n != was && !n.empty());
  return n.empty() ? dev : n;
}

// ---------------------------------------------------------------- generic MIDI (keyboards, knobs)
// Keyboards that play MPE from the box. All others say so themselves, or show it (Generic::shows)
bool playsMpe(const std::string& device) {
  const std::string n = lower(device);
  for (const char* k : {"seaboard", "roli", "lumi keys", "linnstrument", "osmose", "ableton push 3", "push 3", "erae", "continuum", "haken", "exquis", "striso", "joué", "joue", "instrument 1", "k-board"})
    if (n.find(k) != std::string::npos) return true;
  return false;
}

// Its fingers: ctl/fingers.h. MIDI 2.0 needs no channels for them: a note is moved by its name (move()), and gets a finger here from the
// first time on.
namespace {
class Generic : public Surface, Fingers<int> {
 public:
  Generic(Hub& h, std::string dev, std::string box) : fHub(h), fDev(std::move(dev)), fBox(std::move(box)) { fKnown = playsMpe(fDev); look(); }
  const char* profile() const override { return "generic"; }
  void attach() override {}
  bool fingers() const override { return channels() || names(); }
  void detach() override {
    const song::PlayingFrom player(fHub.inputPlayer(*this));
    for (auto& [key, t] : fOn) fHub.model().key(t, false, key & 127, 0, key >> 8);
    fOn.clear();
    for (int t : fPedal) fHub.model().cc(t, 64, 0);
    fPedal.clear();
    letGo();
  }
  void direct(DirectRoute& r) override {
    look();
    r.mpe = mpe;
    r.cc = true;
    r.pressure = mpe.pressure;
    r.wheel = DirectRoute::Bend;
    r.named = true;
    for (int t : targets()) if (std::string id = fHub.model().soundId(t); !id.empty()) r.tracks.push_back(std::move(id));
  }
  void refresh() override {  // another track, another song, or the switch in Settings
    const song::PlayingFrom player(fHub.inputPlayer(*this));
    look();
    const bool on = fingers();
    if (!on) letGo();
    if (on) fHub.model().mpeTracks(targets());
    else if (fMpe) fHub.model().mpeTracks({});
    fMpe = on;
  }
  bool message(const uint8_t* b, size_t n) override {
    Model& m = fHub.model();
    if (n >= 6 && b[0] == 0xF0 && b[1] == 0x7F && b[3] == 6) {  // a keyboard's transport buttons (MIDI Machine Control)
      const int k = b[4];
      if (k == 1) fHub.follow().command("stop");
      else if (k == 2 || k == 3) m.play();
      else if (k == 9) m.stop();
      else if (k == 6) m.record();
      return true;
    }
    if (n < 2 || b[0] >= 0xF0) return false;
    const int c = b[0] & 0xF0, ch = b[0] & 15, d1 = b[1], d2 = n > 2 ? b[2] : 0;
    const MidiFine fine = midiFine();
    const float v = fine.on ? (float)fine.v : c == 0xE0 ? (float)(((d2 << 7) | d1) - 8192) / 8192.f : (float)(c == 0xD0 ? d1 : d2) / 127.f;
    look();
    if (c == 0x90 && d2 > 0) fHub.keyboardPlayed(fBox);
    const bool off = c == 0x80 || (c == 0x90 && !d2);
    if (off) {
      for (auto it = fOn.begin(); it != fOn.end();)
        if (it->first == (ch << 8 | d1)) { m.key(it->second, false, d1, 0, ch); it = fOn.erase(it); } else ++it;
    }
    if (read(ch, c, d1, d2, v, fine.on)) return true;
    if (off || ((c == 0xA0 || c == 0xD0) && !mpe.pressure)) return true;
    auto tracks = targets();
    const int key = ch << 8 | d1;
    if (c == 0x90 && d2 > 0) {
      for (int t : tracks) m.key(t, true, d1, v, ch), fOn.emplace_back(key, t);  // every one of them lets go later
      return true;
    }
    if (c == 0xE0) { for (int t : tracks) m.bend(t, v); return true; }
    if (c == 0xB0 && d1 == 64) {  // the pedal comes up where it went down, too
      if (v > 0) fPedal.insert(tracks.begin(), tracks.end());
      else { fPedal.insert(tracks.begin(), tracks.end()); tracks.assign(fPedal.begin(), fPedal.end()); fPedal.clear(); }
    }
    if (c == 0xB0) { for (int t : tracks) m.cc(t, d1, v); return true; }
    if (c == 0xA0) { for (int t : tracks) m.pressure(t, d1, v); return true; }
    if (c == 0xD0) { for (int t : tracks) m.pressure(t, -1, v); return true; }
    return false;
  }
  void move(const MidiNoteMove& mv) override {
    look();
    const bool was = fingers();
    moveNamed(mv);
    if (!was && fingers()) refresh();
  }

 private:
  void look() { mpe = {!fHub.mpe() ? Mpe::Off : fHub.mpeAll() ? Mpe::Always : Mpe::Auto, fKnown, fHub.pressure()}; }  // Settings
  void sound(const int& t, const song::LiveEvent& e) override { fHub.model().mpe(t, e); }
  void begins(const std::vector<int>& tracks) override { fHub.model().mpeTracks(tracks); }
  void switched() override {
    for (auto& [key, t] : fOn) fHub.model().key(t, false, key & 127, 0, key >> 8);
    fOn.clear();
    letGo();
    refresh();
  }
  std::vector<int> targets() override { return fHub.keyboardPlays(fBox); }  // armed instrument tracks, else the selected one
  Hub& fHub;
  std::string fDev, fBox;
  std::vector<std::pair<int, int>> fOn;  // MIDI channel and pitch, track
  std::set<int> fPedal;  // the tracks whose sustain pedal is down
  bool fKnown = false;  // it plays MPE by its name
  bool fMpe = false;
};
}  // namespace

// ---------------------------------------------------------------- hub
Hub::Hub(std::unique_ptr<MidiSystem> midi, Model& model, frame::Prefs* prefs, std::function<double()> clock)
    : fMidi(std::move(midi)), fModel(model), fPrefs(prefs), fClock(std::move(clock)), fMaps(model, prefs), fFollow(model), fTemplates(fMaps, prefs) {
  fStopped = fPrefs && fPrefs->get("midi.stopAll").boolean();
  if (fPrefs) for (const auto& [id, box] : fPrefs->get("midi.pushBoxes").o)
    if (!id.empty() && !box.str().empty()) fPushBoxes.emplace(id, box.str());
  if (fPrefs && fPrefs->get("midi.mpe").type == frame::Json::Bool) fPrefs->set("midi.mpe", frame::Json(fPrefs->get("midi.mpe").boolean() ? "on" : "auto"));  // it was a switch up to 1.868
  fMaps.onChanged = [this] {
    changed();
    routeKeys();
    appChangedSoon();
  };
  fPushMap = std::make_unique<PushMap>(prefs);
  fPushMap->onChange = [this] {
    if (Push1* p = push()) p->refresh();
    changed();
  };
  fFollow.say = fTemplates.say = [this](const std::string& t) { tell(t); };
  fTemplates.onChanged = [this] { routeKeys(); changed(); };
  fMaps.resolve = [this](const std::string& t) { return fFollow.resolve(t); };
  fMaps.command = [this](const std::string& c) { fFollow.command(c); };
  fMaps.pad = [this](const std::string& dev, int ch, int num, int pad, int raw) { return templatePad(dev, ch, num, pad, raw); };
  fMaps.say = [this](const std::string& t) { tell(t); };
  setMidi(std::move(fMidi));
}

// template pads still held on a controller that goes ("" = on every one): their notes end
void Hub::padsUp(const std::string& name) {
  for (auto it = fPads.begin(); it != fPads.end();)
    if (name.empty() || it->first.rfind(name + ":", 0) == 0) { fModel.note(it->second.first, false, it->second.second, 0); it = fPads.erase(it); }
    else ++it;
}

void Hub::setMidi(std::unique_ptr<MidiSystem> m) {
  if (fMidi) fMidi->direct->lamp(nullptr);
  padsUp("");
  if (onPorts) onPorts(false);
  for (auto& d : fDevs)
    if (d->s) d->s->detach();
  fDevs.clear();
  if (fMidi) {
    fMidi->direct->lamp(nullptr);
    fMidi->direct->route({}, {});
  }
  fMidi = std::move(m);
  if (fMidi) {
    fMidi->direct->lamp([to = fMidi.get()](const std::string& out, const uint8_t* b, size_t n) { to->sendPadLight(out, b, n); });
    fMidi->onMessage = [this](const std::string& id, const uint8_t* b, size_t n) { message(id, b, n); };
    fMidi->onNoteMove = [this](const std::string& id, const MidiNoteMove& m) { move(id, m); };
    fMidi->onPortsChanged = [this] { scan(); };
  }
  scan();
}

Hub::~Hub() {
  if (fMidi) {
    fMidi->direct->lamp(nullptr);
    fMidi->direct->route({}, {});
  }
  padsUp("");
  if (onPorts) onPorts(false);
  if (fPractice) fPractice->detach();
  for (auto& d : fDevs)
    if (d->s) d->s->detach();  // goodbye: screens cleared, lights dark
  if (fMidi) {
    fMidi->onMessage = nullptr;
    fMidi->onNoteMove = nullptr;
    fMidi->onPortsChanged = nullptr;
  }
}

bool Hub::mpe() const { return !fPrefs || fPrefs->get("midi.mpe").str("auto") != "off"; }
bool Hub::mpeAll() const { return fPrefs && fPrefs->get("midi.mpe").str("auto") == "on"; }
bool Hub::eachItsOwn() const { return !fPrefs || fPrefs->get("midi.twoKeys").str("own") != "same"; }
std::vector<std::string> Hub::keyboards() const {
  std::vector<std::string> r;
  for (auto& d : fDevs) if (d->s && std::string(d->s->profile()) == "generic") r.push_back(d->box);
  return r;
}
std::vector<int> Hub::keyboardPlays(const std::string& box) {
  if (cablePins) if (const auto pins = cablePins(box)) {  // a Play cable says where this keyboard goes
    std::vector<int> r;
    const auto ts = fModel.tracks();
    for (int i = 0; i < (int)ts.size(); ++i)
      if (ts[(size_t)i].inst && std::find(pins->begin(), pins->end(), ts[(size_t)i].id) != pins->end()) r.push_back(i);
    return r;
  }
  return fKeys.of(box, keyboards(), fModel.tracks(), fModel.selectedTrack(), eachItsOwn());
}
std::optional<std::vector<std::string>> Hub::pushTargets(const Surface& push) const {
  if (cablePins) for (const auto& d : fDevs) if (d->s.get() == &push) return cablePins(d->box);
  return std::nullopt;
}
std::string Hub::pushHarmonySource(const Surface& push) const {
  for (const auto& d : fDevs) if (d->s.get() == &push) return al::magnet::pushSourceFor(d->box);
  return al::magnet::pushSource;
}
uint32_t Hub::inputPlayer(const Surface& surface) const {
  for (const auto& d : fDevs) if (d->s.get() == &surface) return song::playerId(d->inId);
  return song::livePlayer;
}
void Hub::keyboardPlayed(const std::string& box) {
  if (fKeys.touch(box, eachItsOwn() ? keyboardPlays(box) : std::vector<int>{}, fModel.tracks())) fKeyMoved = true;
}
std::string Hub::keyboardTrack(const Device& d) {
  const auto ts = fModel.tracks();
  if (!eachItsOwn() || !d.s || std::string(d.s->profile()) != "generic" || fKeys.marks(keyboards(), ts).empty()) return "";
  const int t = fKeys.trackOf(d.box, ts);
  return t < 0 ? "" : ts[(size_t)t].name;
}
bool Hub::pressure() const { return !fPrefs || fPrefs->get("midi.pressure").boolean(true); }

Device* Hub::find(const std::string& name) {
  for (auto& d : fDevs)
    if (d->name == name) return d.get();
  return nullptr;
}

bool Hub::autoOn(const Device& d) const {
  if (fStopped || !d.halt.empty()) return false;
  if (fPrefs) {
    frame::Json sw = fPrefs->get("midi.devices");
    if (auto* j = sw.find(d.name)) return j->boolean();
    if (isPush1(d.name) && !fPrefs->get("midi.push1").boolean(true)) return false;
  }
  if (d.name == "Fortuan") return true;  // our own port: what another program sends there is meant for us
  return !d.isVirtual;  // every hardware controller is plug-and-play; virtual ports only when the user says so
}

void Hub::scan() {
  if (!fMidi) return;
  auto ports = fMidi->ports();
  std::vector<std::unique_ptr<Device>> next;
  bool pushBoxesChanged = false;
  for (auto& p : ports) {
    if (!p.input) continue;
    auto d = std::make_unique<Device>();
    d->name = devName(p.name);
    d->inId = p.id;
    d->box = boxName(d->name);
    d->isVirtual = isVirtualPort(p);
    if (isPush1(d->name) && !d->isVirtual) {
      if (const auto known = fPushBoxes.find(d->inId); known != fPushBoxes.end()) d->box = known->second;
      else {
        while (std::any_of(fPushBoxes.begin(), fPushBoxes.end(), [&](const auto& item) { return item.second == d->box; }))
          d->box += "'";
        fPushBoxes.emplace(d->inId, d->box);
        pushBoxesChanged = true;
      }
    } else for (auto& o : next) if (o->name == d->name) d->box += "'";
    for (auto& o : ports)
      if (!o.input && devName(o.name) == d->name) d->outId = o.id;
    next.push_back(std::move(d));
  }
  if (pushBoxesChanged && fPrefs) {
    auto boxes = frame::Json::object();
    for (const auto& [id, box] : fPushBoxes) boxes.set(id, box);
    fPrefs->set("midi.pushBoxes", std::move(boxes));
  }
  // keep devices that are still there (their state), start the new ones, say goodbye to the gone ones
  for (auto& old : fDevs) {
    auto it = std::find_if(next.begin(), next.end(), [&](auto& n) { return n->inId == old->inId; });
    if (it == next.end()) {
      padsUp(old->name);
      if (old->s) old->s->detach();
      fMidi->close(old->inId);
    } else {
      (*it)->on = old->on;
      (*it)->s = std::move(old->s);
      (*it)->halt = old->halt;
      (*it)->startedOut = old->startedOut;
      (*it)->startedAs = old->startedAs;
      (*it)->again = old->again;
    }
  }
  fDevs = std::move(next);
  for (auto& d : fDevs) {
    // a box that has just been switched on shows its ports one by one: the input first, its name or its output a moment
    // later. What was started on half of it starts again with the whole.
    if (d->s && (d->startedOut != d->outId || kindOf(*d) != d->startedAs)) stopSurface(*d);
    if (!d->s && autoOn(*d)) startSurface(*d);
  }
  if (log) {
    std::string l = !fMidi->error().empty() ? fMidi->error() : fDevs.empty() ? "no MIDI devices" : "";
    for (auto& d : fDevs)
      l += (l.empty() ? "" : "; ") + d->name + (d->outId.empty() ? " (no output)" : "") + ": " +
           (d->s ? d->s->profile() : !d->halt.empty() ? "stopped, " + d->halt : fStopped ? "all stopped" : d->isVirtual ? "off, software" : "off");
    if (l != fLogged) log(fLogged = l);
  }
  routeKeys();
  if (onPorts) onPorts(true);
  changed();
  rewake();
}

void Hub::startSurface(Device& d) {
  fMidi->open(d.inId);
  if (!d.outId.empty()) fMidi->open(d.outId);
  const std::string out = d.outId;
  const auto toDevice = [this, out](const uint8_t* b, size_t n) { send(out, b, n); };
  const std::string kind = kindOf(d);
  if (kind == "push1") {
    if (fPractice) { fPractice->detach(); fPractice.reset(); }  // the real one is here
    d.s = std::make_unique<Push1>(*this, toDevice);
  } else if (kind == "mcu" || kind == "hui") {
    d.s = std::make_unique<Mackie>(*this, d.name, kind == "hui", toDevice);
  } else if (kind != "generic") {
    d.s = std::make_unique<Grid>(*this, kind, toDevice);
  } else {
    d.s = std::make_unique<Generic>(*this, d.name, d.box);
    fTemplates.greet(d.name);
  }
  d.on = true;
  d.startedOut = d.outId;
  d.startedAs = kind;
  d.s->attach();
  // a Push still shows its own start picture when its ports appear, and forgets what it was sent: say it again
  d.again.clear();
  if (d.s->saysAgain()) d.again = {now() + 1, now() + 3, now() + 6};
  if (std::string(d.s->profile()) == "generic") d.s->refresh();
}

void Hub::setOn(const std::string& name, bool on) {
  Device* d = find(name);
  if (!d) return;
  if (fPrefs) {
    frame::Json sw = fPrefs->get("midi.devices");
    if (sw.type != frame::Json::Obj) sw = frame::Json::object();
    sw.set(name, on);
    fPrefs->set("midi.devices", sw);
  }
  d->halt.clear();
  d->count = d->echoes = 0;
  if (on && fStopped) { stopAll(false); return; }  // the switch says "use it": that starts the controllers again
  if (on && !d->s) startSurface(*d);
  if (!on) stopSurface(*d);
  changed();
  rewake();
  routeKeys();
}

void Hub::stopSurface(Device& d) {
  fMidi->close(d.inId);  // stop new hits before sending the surface's final lights
  if (d.s) {
    padsUp(d.name);
    d.s->detach();
    d.s.reset();
  }
  d.on = false;
  d.again.clear();
  routeKeys();
}

void Hub::stopAll(bool stop) {
  fStopped = stop;
  if (fPrefs) fPrefs->set("midi.stopAll", stop);
  if (stop) {
    for (auto& d : fDevs)
      if (d->s) stopSurface(*d);
  } else {
    for (auto& d : fDevs) d->halt.clear();
    scan();
  }
  changed();
  rewake();
}

void Hub::tell(const std::string& t) {
  if (say) say(t);
  else fLater.push_back(t);
}

std::string Hub::worksAs(const std::string& name) const {
  const frame::Json as = fPrefs ? fPrefs->get("midi.worksAs") : frame::Json();
  return as.get(name);
}
std::string Hub::looksLike(const std::string& name) const {
  const std::string m = mackieByName(name);
  if (!m.empty()) return m;
  const std::string g = Grid::byName(name);
  if (g.rfind("lp", 0) == 0 && name.rfind("MIDIIN", 0) != 0)  // Windows: a Launchpad's second port is the one that takes orders
    for (auto& d : fDevs)
      if (d->name.rfind("MIDIIN", 0) == 0 && Grid::byName(d->name) == g) return {};
  return g;
}
std::string Hub::kindOf(const Device& d) const {
  const std::string as = worksAs(d.name);
  if (!as.empty()) return as;
  if (isPush1(d.name) && !d.isVirtual) return "push1";
  const std::string looks = looksLike(d.name);
  return !looks.empty() && surface(d.name) ? looks : "generic";
}
int Hub::surfaces(const std::string& profile) const {
  int n = 0;
  for (auto& d : fDevs) n += d->s && profile == d->s->profile();
  return n;
}
void Hub::restart(const std::string& name) {
  Device* d = find(name);
  if (!d || !d->s) return;
  stopSurface(*d);
  startSurface(*d);
}
void Hub::setWorksAs(const std::string& name, const std::string& kind) {
  if (!fPrefs || worksAs(name) == kind) return;
  const frame::Json was = fPrefs->get("midi.worksAs");
  frame::Json as = frame::Json::object();
  for (auto& [k, v] : was.o)
    if (k != name) as.set(k, v);
  if (!kind.empty()) as.set(name, kind);
  fPrefs->set("midi.worksAs", as);
  restart(name);
  changed();
  rewake();
}

bool Hub::surface(const std::string& name) const {
  if (!fPrefs) return false;
  const std::string as = worksAs(name);
  if (!as.empty() && as != "generic") return true;
  const frame::Json sw = fPrefs->get("midi.surfaces");
  const frame::Json* j = sw.find(name);
  // a surface or grid known by its name works at once (Ilja, 30 Dec 2026: controllers are not a set-up); the user can say no
  return j ? j->boolean() : !looksLike(name).empty();
}
void Hub::setSurface(const std::string& name, bool on) {
  if (!fPrefs) return;
  frame::Json sw = fPrefs->get("midi.surfaces");
  if (sw.type != frame::Json::Obj) sw = frame::Json::object();
  sw.set(name, on);
  fPrefs->set("midi.surfaces", sw);
  if (Device* d = find(name); d && d->s && kindOf(*d) != d->s->profile() && !(std::string(d->s->profile()) == "grid" && on)) restart(name);
  fMaps.resend(name);
  changed();
  appChangedSoon();
}

// ---------------------------------------------------------------- what goes out, and the guard against loops
static uint32_t shortKey(const uint8_t* b, size_t n) {
  return (uint32_t)b[0] << 16 | (uint32_t)(n > 1 ? b[1] : 0) << 8 | (n > 2 ? b[2] : 0);
}

void Hub::send(const std::string& outId, const uint8_t* b, size_t n) {
  if (outId.empty() || !fMidi) return;
  fMidi->flushPadLights();
  const double t = now();  // before it goes out: an echo can be back before send() returns
  fMidi->send(outId, b, n);
  if (onMidi)
    for (auto& d : fDevs)  // the lights, meters and screen of a surface are its picture, not music that goes out
      if (d->outId == outId && d->s && std::string(d->s->profile()) == "generic") onMidi(true);
  if (n < 1 || n > 3) return;
  if (fEcho.size() > 4096) {
    for (auto it = fEcho.begin(); it != fEcho.end();) it = t - it->second > 1 ? fEcho.erase(it) : std::next(it);
    if (fEcho.size() > 4096) fEcho.clear();
  }
  fEcho[shortKey(b, n)] = t;
}

// A device whose output comes back into its input (a cable, a virtual port) would play its own lights: what we sent and
// read back within 50 ms is dropped (by when it came in: the UI thread may have been busy since), and a device that keeps
// doing it, or floods us, is stopped with a line to the user.
bool Hub::guard(Device& d, const uint8_t* b, size_t n) {
  const double t = now();
  if (t - d.t0 > 1) { d.t0 = t; d.count = d.echoes = 0; }
  ++d.count;
  const int c = n ? b[0] & 0xF0 : 0;
  const std::string profile = d.s->profile();
  // never dropped: a note-off (a lost one is a stuck note), and a motor fader (the hand may put it where it was just sent)
  const bool off = n == 3 && (c == 0x80 || (c == 0x90 && b[2] == 0) || (c == 0xE0 && profile == "mcu") ||
                              (c == 0xB0 && profile == "hui" && (b[1] < 8 || (b[1] >= 0x20 && b[1] < 0x28))));
  double ago = 10;
  if (!off && n >= 1 && n <= 3)
    if (auto it = fEcho.find(shortKey(b, n)); it != fEcho.end()) {
      const double d1 = t - midiEventAge() - it->second;
      if (d1 > -0.005) ago = std::max(0.0, d1);  // earlier than that: it came in before we sent it, so it is no echo
    }
  // 127 and 0 are what a Push button sends, and also what a glowing light is stepped through: a finger, unless other
  // lights came back in this second too
  // (a Mackie button sends 127 too, the same as its light)
  const bool finger = n == 3 && !d.echoes && (profile == "push1" ? c == 0xB0 && (b[2] == 127 || b[2] == 0) : profile == "mcu" && c == 0x90 && b[2] == 127);
  if (ago <= 1 && !finger) ++d.echoes;
  // the lights around a Mackie's knobs and its clock: no box ever sends those itself, so they can only be our own:
  // they weigh more
  if (ago <= 1 && profile == "mcu" && c == 0xB0 && b[1] >= 0x30 && b[1] < 0x4C) d.echoes += 8;
  // ten fingers that bend and press send thousands of messages a second
  const bool flood = d.count > (d.s->fingers() ? 12000 : 1500), loop = d.echoes >= 24 && d.echoes >= d.count * 0.6;
  if (flood || loop) {
    stopSurface(d);
    d.halt = flood ? "flood" : "loop";
    tell(flood ? "Fortuan stopped listening to " + d.name + ": it sends far too many messages. Turn it on again in Controllers."
          : "Fortuan stopped listening to " + d.name + ": what it sends there comes straight back (a MIDI loop). Turn it on again in Controllers.");
    changed();
    return true;
  }
  // a Push button only sends 127 or 0: any other value that equals a light we sent is that light, however late
  const bool light = ago <= 1 && c == 0xB0 && b[2] != 0 && b[2] != 127 && b[1] >= 20 && (b[1] < 71 || b[1] > 79) && b[1] != 14 && b[1] != 15 &&
                     profile == "push1";
  return (ago <= 0.05 && !finger) || light;
}

void Hub::practise(bool on) {
  if (on == practising()) return;
  if (on) {
    if (push()) return;
    fPractice = std::make_unique<Push1>(*this, [](const uint8_t*, size_t) {});
    fPractice->attach();
  } else {
    fPractice->detach();
    fPractice.reset();
  }
  changed();
  rewake();
}

Push1* Hub::push() {
  for (auto& d : fDevs)
    if (d->s && std::string(d->s->profile()) == "push1") return static_cast<Push1*>(d->s.get());
  return fPractice.get();
}

Grid* Hub::grid() {
  for (auto& d : fDevs)
    if (d->s && std::string(d->s->profile()) == "grid") return static_cast<Grid*>(d->s.get());
  return nullptr;
}

void Hub::message(const std::string& inId, const uint8_t* b, size_t n) {
  for (auto& d : fDevs) {
    if (d->inId != inId || !d->s) continue;
    // The light already went out, even if the guard or MIDI learn takes the message.
    const std::string profile = d->s->profile();
    if (midiSounded() && midiSounded()->padLit && profile == "grid") {
      static_cast<Grid&>(*d->s).directPadLit(b[1]);
      rewake();
    }
    if (guard(*d, b, n)) return;
    if (n >= 2 && b[0] < 0xF0) {
      const int c = b[0] & 0xF0, d2 = n > 2 ? b[2] : 0;
      const char type = c == 0xB0 ? 'c' : c == 0xE0 ? 'p' : c == 0x90 || c == 0x80 ? 'n' : 'a';
      last = {d->name, type, b[0] & 15, c == 0xE0 ? 0 : b[1], c == 0xE0 ? (d2 << 7) | b[1] : d2};
      if (onActivity) onActivity();
      for (auto& [who, f] : heard) f(d->name);
      if (onMidi) onMidi(false);
      // the touch notes of a Push knob say nothing to MIDI learn: the turn does
      // (nor a motor fader's, nor how a HUI numbers its buttons)
      const bool touch = (type == 'n' && ((b[1] < 36 && profile == "push1") || (b[1] >= 104 && profile == "mcu") || profile == "hui")) ||
                         (type == 'c' && profile == "hui" && (b[1] == 0x0F || b[1] == 0x2F));
      const bool done = fMaps.learnOn() && type == 'c' && profile == "push1" && b[1] == p1::User;  // the button that ends MIDI learn
      const auto* sounded = midiSounded();
      const bool fingerOff = n == 3 && (c == 0x80 || (c == 0x90 && !d2)) && sounded &&
                            std::any_of(sounded->begin(), sounded->end(), [](const auto& event) { return event.second.kind == song::LiveEvent::FingerOff; });
      if (!touch && !done && !fingerOff && learnInput(d->name, b, n)) return;
    }
    const bool was = d->s->fingers();
    const song::PlayingFrom player(song::playerId(inId));
    d->s->message(b, n);
    if (std::exchange(fKeyMoved, false)) {  // the first key of another keyboard, or on another track
      routeKeys();
      if (const std::string t = keyboardTrack(*d); !t.empty() && say) say(d->name + " plays " + t);
      changed();
    }
    if (d->s && d->s->fingers() != was) routeKeys();  // it has just said or shown that it plays MPE
    rewake();
    return;
  }
}

void Hub::move(const std::string& inId, const MidiNoteMove& m) {
  for (auto& d : fDevs) {
    if (d->inId != inId || !d->s) continue;
    const uint8_t b[3] = {(uint8_t)(0xE0 | m.ch), (uint8_t)m.note, 0};
    if (guard(*d, b, 3)) return;
    const song::PlayingFrom player(song::playerId(inId));
    d->s->move(m);
    if (onMidi) onMidi(false);
    rewake();
    return;
  }
}

void Hub::tick() {
  const double t = now();
  fAsked = -1;
  if (say && !fLater.empty()) {
    for (auto& l : fLater) say(l);
    fLater.clear();
  }
  if (fStale >= 0) {
    fStale = -1;
    fMaps.songChanged();
    for (auto& d : fDevs)
      if (d->s) d->s->refresh();
    if (fPractice) fPractice->refresh();
    paintApp();
    routeKeys();
    if (fFbDue < 0) fFbDue = t;
  }
  if (fFbDue >= 0 && fFbDue <= t + 0.002) feedback(t);
  for (auto& d : fDevs)
    if (d->s) {
      const song::PlayingFrom player(song::playerId(d->inId));
      if (!d->again.empty() && d->again.front() <= t + 0.002) {
        d->again.erase(d->again.begin());
        d->s->sayAgain();
      }
      double due = d->s->nextDue();
      if (due >= 0 && due <= t + 0.002) d->s->tick(t);
    }
  if (fPractice)
    if (const double due = fPractice->nextDue(); due >= 0 && due <= t + 0.002) fPractice->tick(t);
  rewake();
}

// The values of mapped controls go back to control surfaces: at most 30 times a second, only what changed. Lanes and
// modulators move them without a song change, so while playing it looks again 15 times a second (only then).
void Hub::feedback(double t) {
  fFbDue = -1;
  auto wants = [this](const std::string& dev) { return surface(dev); };
  if (fMaps.all().empty() || !fMaps.wantsFeedback(wants)) return;
  if (fFbAt >= 0 && t - fFbAt < 0.033 && t >= fFbAt) { fFbDue = fFbAt + 0.033; return; }
  fFbAt = t;
  for (auto& o : fMaps.feedback(wants))
    for (auto& d : fDevs)
      if (d->s && d->name == o.dev) send(d->outId, o.bytes.data(), o.bytes.size());
  if (fModel.playing()) fFbDue = t + 0.066;
}

double Hub::nextDue() const {
  double best = fStale;
  if (say && !fLater.empty()) return now();
  if (fFbDue >= 0 && (best < 0 || fFbDue < best)) best = fFbDue;
  for (auto& d : fDevs)
    if (d->s) {
      double due = d->s->nextDue();
      if (due >= 0 && (best < 0 || due < best)) best = due;
      if (!d->again.empty() && (best < 0 || d->again.front() < best)) best = d->again.front();
    }
  if (fPractice)
    if (const double due = fPractice->nextDue(); due >= 0 && (best < 0 || due < best)) best = due;
  return best;
}

// What a port plays goes straight to the engine; what teaches, or moves a linked control, comes through this thread.
void Hub::routeKeys() {
  if (!fMidi) return;
  DirectNotes::Routes r;
  const bool plays = !fStopped && !fMaps.learnOn() && fMaps.relearning().empty();
  const bool learnNotes = (fMaps.learnOn() && !fMaps.picked().empty()) || !fMaps.relearning().empty();
  for (auto& d : fDevs) {
    if (!d->s) continue;
    DirectRoute& to = r[d->inId];
    d->s->direct(to);
    to.learnNotes = to.named && learnNotes;
    to.lightOut = d->outId;
    if (!plays || (fTemplates.guiding() && fTemplates.guideDevice() == d->name)) {
      to.tracks.clear(); to.song.reset(); to.pushHarmony = false;
    }
    for (auto& m : fMaps.all())
      if (m.dev == "*" || m.dev == d->name) to.linked.push_back(DirectRoute::control((m.type == 'n' ? 0x90 : m.type == 'p' ? 0xE0 : 0xB0) | m.ch, m.num));
  }
  fMidi->direct->route(std::move(r), fModel.liveSink());
  fModel.keyboardMarks(eachItsOwn() ? fKeys.marks(keyboards(), fModel.tracks()) : std::map<std::string, std::string>{});
}

SongPads& Hub::songPads() {
  if (!fSongPads) {
    fSongPads = std::make_unique<SongPads>(fPrefs ? fPrefs->dir() + "/Push songs" : std::string());
    fSongPads->sounds = [this](std::shared_ptr<perform::Deck> d) { fModel.padSong(std::move(d)); };
    fSongPads->routed = [this] { routeKeys(); };
    if (fPrefs) {  // one number: a bit for every switch that is off
      const int off = (int)fPrefs->get("push.adaptOff").num();
      fSongPads->adapt({!(off & 1), !(off & 2), !(off & 4), !(off & 8)});
      fSongPads->keep = [this](const perform::Adapting& a) { fPrefs->set("push.adaptOff", frame::Json(!a.on + 2 * !a.timing + 4 * !a.variants + 8 * !a.shapes)); };
      fSongPads->lead(fPrefs->flag("push.lead"));
      fSongPads->keepLead = [this](bool on) { fPrefs->set("push.lead", frame::Json(on)); };
      fSongPads->atBar(fPrefs->flag("push.speedAtBar"));
      fSongPads->keepBar = [this](bool on) { fPrefs->set("push.speedAtBar", frame::Json(on)); };
    }
  }
  return *fSongPads;
}

void Hub::rewake() {
  const double due = nextDue();
  if (due < 0 || !wakeAt) return;
  if (fAsked >= 0 && std::fabs(fAsked - due) < 0.0005) return;
  fAsked = due;
  wakeAt(due);
}

void Hub::appChanged() {
  fMaps.songChanged();
  if (fFbDue < 0) fFbDue = now();
  for (auto& d : fDevs)
    if (d->s) d->s->refresh();
  paintApp();
  routeKeys();
  rewake();
}

void Hub::appChangedSoon() {
  if (fStale >= 0) return;
  bool any = !appPaint.empty();
  for (auto& d : fDevs) any |= d->s != nullptr;
  if (!any) return;
  fStale = now();
  rewake();
}

// ---------------------------------------------------------------- MIDI learn
bool Hub::learnInput(const std::string& dev, const uint8_t* b, size_t n) {
  if (n < 2 || b[0] >= 0xF0) return false;
  const int c = b[0] & 0xF0, d2 = n > 2 ? b[2] : 0;
  const char type = c == 0xB0 ? 'c' : (c == 0x90 || c == 0x80) ? 'n' : c == 0xE0 ? 'p' : 0;
  if (!type) return false;
  const int ch = b[0] & 15, num = type == 'p' ? 0 : b[1], raw = type == 'p' ? (d2 << 7) | b[1] : c == 0x80 ? 0 : d2;
  if (!fMaps.learnOn() && fMaps.relearning().empty() && fTemplates.input(dev, type, ch, num, raw)) return true;
  return fMaps.input(dev, type, ch, num, raw);
}

// A template's pad plays the drum kit: the armed one, else the selected track when it is one
bool Hub::templatePad(const std::string& dev, int ch, int num, int pad, int raw) {
  const std::string key = dev + ":" + std::to_string(ch) + ":" + std::to_string(num);
  auto held = fPads.find(key);
  if (raw == 0) {
    if (held == fPads.end()) return false;
    fModel.note(held->second.first, false, held->second.second, 0);
    fPads.erase(held);
    return true;
  }
  const auto ts = fModel.tracks();
  int t = -1;
  for (int i = 0; i < (int)ts.size(); ++i)
    if (ts[i].arm && ts[i].drum) t = i;
  const int s = fModel.selectedTrack();
  if (t < 0 && s >= 0 && s < (int)ts.size() && ts[s].drum) t = s;
  if (t < 0) return false;
  if (held != fPads.end()) fModel.note(held->second.first, false, held->second.second, 0);
  fPads[key] = {t, 36 + pad};
  fModel.note(t, true, 36 + pad, raw / 127.f);
  return true;
}

std::string Hub::status() const {
  if (!fMidi) return "MIDI is not available on this system yet";
  if (!fMidi->error().empty()) return fMidi->name() + " could not start: " + fMidi->error();
  if (fStopped) return "All controllers are stopped: Fortuan ignores MIDI controllers and sends them nothing.";
  int on = 0;
  bool push = false;
  for (auto& d : fDevs) {
    on += d->on;
    push |= d->s && std::string(d->s->profile()) == "push1";
  }
  return fMidi->name() + ": " + std::to_string(fDevs.size()) + " device" + (fDevs.size() == 1 ? "" : "s") + ", " +
         std::to_string(on) + " on" + (push ? ", Push 1 connected" : "");
}

// ---------------------------------------------------------------- virtual MIDI
bool VirtualMidi::open(const std::string& id) {
  if (!isOpen(id)) fOpen.push_back(id);
  return true;
}
void VirtualMidi::close(const std::string& id) { fOpen.erase(std::remove(fOpen.begin(), fOpen.end(), id), fOpen.end()); }
bool VirtualMidi::isOpen(const std::string& id) const { return std::find(fOpen.begin(), fOpen.end(), id) != fOpen.end(); }
bool VirtualMidi::send(const std::string& outId, const uint8_t* b, size_t n) {
  if (!isOpen(outId)) return false;
  sent.push_back({outId, std::vector<uint8_t>(b, b + n), midiNowNs()});
  return true;
}
void VirtualMidi::plug(MidiPort in, MidiPort out) {
  in.input = true;
  fPorts.push_back(in);
  if (!out.id.empty()) {
    out.input = false;
    fPorts.push_back(out);
  }
  if (onPortsChanged) onPortsChanged();
}
void VirtualMidi::unplug(const std::string& name) {
  fPorts.erase(std::remove_if(fPorts.begin(), fPorts.end(), [&](const MidiPort& p) { return devName(p.name) == name; }),
               fPorts.end());
  if (onPortsChanged) onPortsChanged();
}
void VirtualMidi::inject(const std::string& inId, std::vector<uint8_t> msg) {
  if (!isOpen(inId)) return;
  if (onMmc && isMmcTransport(msg.data(), msg.size()) && onMmc(inId, msg.data(), msg.size())) return;
  if (isSyncMessage(msg.data(), msg.size())) {
    if (onSync) onSync(inId, msg.data(), msg.size());
  } else if (onMessage) {
    const auto said = direct->play(inId, msg.data(), msg.size());
    MidiSoundedBy sounded(said.get());
    onMessage(inId, msg.data(), msg.size());
  }
}
void VirtualMidi::injectUmp(const std::string& inId, const std::vector<uint32_t>& words) {
  std::vector<MidiIn> got;
  UmpReader().read(words.data(), words.size(), got);
  for (MidiIn& m : got) {
    if (!isOpen(inId)) continue;
    direct->play(inId, m);
    deliver(inId, m, 0);
  }
}

}  // namespace fn::ctl
