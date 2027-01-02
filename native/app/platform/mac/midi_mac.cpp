// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NUI stage 12): Core MIDI for ctl::MidiSystem. Core MIDI reads on its own thread; each complete
// message is posted to the main queue, so the app handles it on the UI thread at once (no frame wait, no lock in the app).
// Hot-plug: the client's notify proc posts "ports changed". A device without an entity (IAC, Network Session, another
// app's port) counts as virtual and is never turned on by itself.
#include <cstdlib>
#include <CoreMIDI/CoreMIDI.h>
#include <dispatch/dispatch.h>
#include <mach/mach_time.h>

#include <algorithm>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>

#include "ctl/direct.h"
#include "ctl/ump.h"

#pragma clang diagnostic ignored "-Wdeprecated-declarations"  // MIDIInputPortCreate / MIDISend: still the simplest path

namespace fn::ctl {
namespace {

std::string cfStr(CFStringRef s) {
  if (!s) return {};
  char buf[512];
  if (!CFStringGetCString(s, buf, sizeof buf, kCFStringEncodingUTF8)) return {};
  return buf;
}
std::string prop(MIDIObjectRef o, CFStringRef key) {
  CFStringRef s = nullptr;
  if (MIDIObjectGetStringProperty(o, key, &s) != noErr || !s) return {};
  std::string r = cfStr(s);
  CFRelease(s);
  return r;
}

class CoreMidi;

// lives as long as any post is in flight: the system may go away first
struct Shared {
  CoreMidi* sys = nullptr;
};

struct Post {
  std::shared_ptr<Shared> sh;
  std::string id;
  MidiIn m;
  bool ports = false;
  int64_t at = midiNowNs();
};

// one input: turns Core MIDI packets into whole messages (running status, SysEx over several packets)
struct InState {
  std::string id;
  std::shared_ptr<Shared> sh;
  std::shared_ptr<DirectNotes> direct;  // keys are played from the MIDI thread
  uint8_t status = 0;
  std::vector<uint8_t> cur, sx;
  bool inSx = false;
  static constexpr size_t kSysExMax = 1u << 20;   // as on Linux: a device that never ends its SysEx takes no more memory
  UmpReader ump;  // a MIDI 2.0 device
};

class CoreMidi : public MidiSystem {
 public:
  CoreMidi() : fSh(std::make_shared<Shared>()) {
    fSh->sys = this;
    auto* ctx = new std::shared_ptr<Shared>(fSh);  // the notify proc's context (kept for the client's life)
    fErr = MIDIClientCreate(CFSTR("Fortuan Native"), &CoreMidi::notify, ctx, &fClient);
    if (fErr == noErr) fErr = MIDIInputPortCreate(fClient, CFSTR("in"), &CoreMidi::read, nullptr, &fIn);
    // MIDI 2.0 devices come through a port of their own, whole: 32-bit values and every note's own bend. All others stay on the first
    if (fErr == noErr) MIDIInputPortCreateWithProtocol(fClient, CFSTR("in 2.0"), kMIDIProtocol_2_0, &fIn2, ^(const MIDIEventList* l, void* c) { readUmp(l, (InState*)c); });
    if (fErr == noErr) fErr = MIDIOutputPortCreate(fClient, CFSTR("out"), &fOut);
    // our own port "Fortuan": other programs on this Mac pick it and are linked, with no IAC bus to set up. Its number stays the
    // same, so they find it again next time (taken by a second Fortuan: that one gets a number of the system's)
    if (fErr == noErr && MIDISourceCreate(fClient, CFSTR("Fortuan"), &fSelfOut) == noErr) MIDIObjectSetIntegerProperty(fSelfOut, kMIDIPropertyUniqueID, 0x46524E31);   // colour: none, a port's number
    if (fErr == noErr && MIDIDestinationCreate(fClient, CFSTR("Fortuan"), &CoreMidi::readSelf, this, &fSelfIn) == noErr) MIDIObjectSetIntegerProperty(fSelfIn, kMIDIPropertyUniqueID, 0x46524E32);   // colour: none, a port's number
  }
  ~CoreMidi() override {
    fSh->sys = nullptr;
    for (auto& [id, src] : fOpenIn) { MIDIPortDisconnectSource(fIn, src.first); if (fIn2) MIDIPortDisconnectSource(fIn2, src.first); }
    if (fClient) MIDIClientDispose(fClient);
    for (auto& [id, src] : fOpenIn) delete src.second;
    delete fSelfState.exchange(nullptr);   // the client is gone: nothing reads it any more
  }
  std::string name() const override { return "Core MIDI"; }
  std::string error() const override {
    return fErr == noErr ? std::string() : "Core MIDI error " + std::to_string((int)fErr) + " (quit and reopen the app)";
  }

  std::vector<MidiPort> ports() override {
    std::vector<MidiPort> r;
    if (fErr != noErr) return r;
    auto add = [&](MIDIEndpointRef e, bool input) {
      SInt32 uid = 0;
      MIDIObjectGetIntegerProperty(e, kMIDIPropertyUniqueID, &uid);
      MidiPort p;
      p.id = std::string(input ? "in:" : "out:") + std::to_string(uid);
      p.name = prop(e, kMIDIPropertyDisplayName);
      if (p.name.empty()) p.name = prop(e, kMIDIPropertyName);
      p.maker = prop(e, kMIDIPropertyManufacturer);
      p.input = input;
      MIDIEntityRef ent = 0;
      p.isVirtual = (MIDIEndpointGetEntity(e, &ent) != noErr || !ent) && !std::getenv("FN_TEST_PORTS");  // tools/native-app/push_app_check.mm
      if (!p.isVirtual) {
        MIDIDeviceRef dev = 0;
        if (MIDIEntityGetDevice(ent, &dev) == noErr && dev) {
          if (p.maker.empty()) p.maker = prop(dev, kMIDIPropertyManufacturer);
        }
      }
      r.push_back(p);
    };
    // our own two are listed the other way round: what others send to "Fortuan" is an input, what we offer them an output
    for (ItemCount i = 0, n = MIDIGetNumberOfSources(); i < n; i++)
      if (MIDIGetSource(i) != fSelfOut) add(MIDIGetSource(i), true);
    for (ItemCount i = 0, n = MIDIGetNumberOfDestinations(); i < n; i++)
      if (MIDIGetDestination(i) != fSelfIn) add(MIDIGetDestination(i), false);
    if (fSelfIn) r.push_back({"in:self", "Fortuan", {}, true, true});
    if (fSelfOut) r.push_back({"out:self", "Fortuan", {}, false, true});
    return r;
  }

  bool open(const std::string& id) override {
    if (fErr != noErr) return false;
    const bool input = id.rfind("in:", 0) == 0;
    if (id == "in:self") {
      if (!fSelfIn) return false;
      if (!fSelfState) fSelfState = new InState{id, fSh, direct};
      fSelfOpen = true;
      return true;
    }
    if (id == "out:self") {
      std::lock_guard<std::mutex> g(fOutM);
      if (fSelfOut) fOpenOut[id] = fSelfOut;
      return fSelfOut != 0;
    }
    MIDIEndpointRef e = find(id);
    if (!e) return false;
    if (!input) {
      std::lock_guard<std::mutex> g(fOutM);
      fOpenOut[id] = e;
      return true;
    }
    if (fOpenIn.count(id)) return true;
    auto* st = new InState{id, fSh, direct};
    SInt32 protocol = 0;
    MIDIObjectGetIntegerProperty(e, kMIDIPropertyProtocolID, &protocol);
    const MIDIPortRef port = fIn2 && protocol == kMIDIProtocol_2_0 ? fIn2 : fIn;
    if (MIDIPortConnectSource(port, e, st) != noErr) { delete st; return false; }
    fOpenIn[id] = {e, st};
    return true;
  }
  void close(const std::string& id) override {
    if (id == "in:self") fSelfOpen = false;
    auto it = fOpenIn.find(id);
    if (it != fOpenIn.end()) {
      MIDIPortDisconnectSource(fIn, it->second.first);
      if (fIn2) MIDIPortDisconnectSource(fIn2, it->second.first);
      // the read proc may still be running on its thread with this state: keep it (a few bytes per unplug)
      fOpenIn.erase(it);
    }
    std::lock_guard<std::mutex> g(fOutM);
    fOpenOut.erase(id);
  }
  bool send(const std::string& outId, const uint8_t* b, size_t n) override { return put(outId, b, n, 0); }
  bool sendAt(const std::string& outId, const uint8_t* b, size_t n, int64_t atNs) override {
    if (outId == "out:self") return false;   // a source of our own keeps no time: the sender waits
    static const mach_timebase_info_data_t base = [] { mach_timebase_info_data_t t; mach_timebase_info(&t); return t; }();
    // from now on, as the two clocks part while the Mac sleeps
    const int64_t wait = std::max<int64_t>(0, atNs - midiNowNs());
    return put(outId, b, n, mach_absolute_time() + (uint64_t)wait * base.denom / base.numer);
  }

 private:
  bool put(const std::string& outId, const uint8_t* b, size_t n, MIDITimeStamp at) {  // at 0: now
    std::lock_guard<std::mutex> g(fOutM);  // the clock sender thread sends too
    auto it = fOpenOut.find(outId);
    if (it == fOpenOut.end()) return false;
    Byte buf[1024];
    if (n + 64 > sizeof buf) return false;
    auto* pl = (MIDIPacketList*)buf;
    MIDIPacket* p = MIDIPacketListInit(pl);
    p = MIDIPacketListAdd(pl, sizeof buf, p, at, n, b);
    if (!p) return false;
    if (outId == "out:self") return MIDIReceived(it->second, pl) == noErr;
    return MIDISend(fOut, it->second, pl) == noErr;
  }
  MIDIEndpointRef find(const std::string& id) {
    const bool input = id.rfind("in:", 0) == 0;
    const ItemCount n = input ? MIDIGetNumberOfSources() : MIDIGetNumberOfDestinations();
    for (ItemCount i = 0; i < n; i++) {
      MIDIEndpointRef e = input ? MIDIGetSource(i) : MIDIGetDestination(i);
      SInt32 uid = 0;
      MIDIObjectGetIntegerProperty(e, kMIDIPropertyUniqueID, &uid);
      if (id == std::string(input ? "in:" : "out:") + std::to_string(uid)) return e;
    }
    return 0;
  }

  static void deliver(void* c) {  // main queue (beside MidiSystem's own, which it calls)
    std::unique_ptr<Post> p((Post*)c);  // main thread, like the destructor: no lock needed to read sys
    CoreMidi* s = p->sh->sys;
    if (!s) return;
    if (p->ports) { if (s->onPortsChanged) s->onPortsChanged(); return; }
    s->MidiSystem::deliver(p->id, p->m, p->at);
  }
  static void readUmp(const MIDIEventList* l, InState* st) {
    std::vector<MidiIn> got;
    const MIDIEventPacket* p = &l->packet[0];
    for (UInt32 k = 0; k < l->numPackets; k++, p = MIDIEventPacketNext(p)) st->ump.read(p->words, p->wordCount, got);
    for (MidiIn& m : got) {
      st->direct->play(st->id, m);
      dispatch_async_f(dispatch_get_main_queue(), new Post{st->sh, st->id, std::move(m), false}, &CoreMidi::deliver);
    }
  }
  static void post(InState* st, std::vector<uint8_t> b) {
    auto said = st->direct->play(st->id, b.data(), b.size());  // first: the sound, then the app
    auto* p = new Post{st->sh, st->id, {std::move(b), {}, {}, std::move(said)}, false};
    dispatch_async_f(dispatch_get_main_queue(), p, &CoreMidi::deliver);
  }
  static void notify(const MIDINotification* n, void* ctx) {
    if (n->messageID != kMIDIMsgSetupChanged) return;
    auto* p = new Post{*(std::shared_ptr<Shared>*)ctx, {}, {}, true};
    dispatch_async_f(dispatch_get_main_queue(), p, &CoreMidi::deliver);
  }
  static void readSelf(const MIDIPacketList* pl, void* me, void*) {
    auto* s = (CoreMidi*)me;
    if (InState* st = s->fSelfOpen ? s->fSelfState.load() : nullptr) read(pl, nullptr, st);
  }
  static void read(const MIDIPacketList* pl, void*, void* srcCtx) {
    auto* st = (InState*)srcCtx;
    const MIDIPacket* p = &pl->packet[0];
    for (UInt32 k = 0; k < pl->numPackets; k++, p = MIDIPacketNext(p)) {
      for (UInt16 i = 0; i < p->length; i++) {
        const uint8_t b = p->data[i];
        if (b >= 0xF8) {  // real time, may sit inside any message: clock / start / continue / stop go to onSync
          if (b == 0xF8 || b == 0xFA || b == 0xFB || b == 0xFC) post(st, {b});
          continue;
        }
        if (b == 0xF0) { st->inSx = true; st->sx.assign(1, b); continue; }
        if (st->inSx) {
          if (b & 0x80 && b != 0xF7) { st->inSx = false; }  // broken SysEx: drop it, read the byte below
          else {
            if (st->sx.size() <= InState::kSysExMax) st->sx.push_back(b);   // a longer one is read to its end and dropped
            if (b == 0xF7) { st->inSx = false; if (st->sx.size() <= InState::kSysExMax) post(st, st->sx); }
            continue;
          }
        }
        if (b & 0x80) { st->status = b; st->cur.assign(1, b); }
        else if (st->status) { if (st->cur.empty()) st->cur.assign(1, st->status); st->cur.push_back(b); }
        else continue;
        const uint8_t hi = st->status & 0xF0;
        const uint8_t s0 = st->status;
        const size_t need = (hi == 0xC0 || hi == 0xD0 || s0 == 0xF1 || s0 == 0xF3) ? 2 : s0 == 0xF2 ? 3 : s0 >= 0xF0 ? 1 : 3;
        if (st->cur.size() >= need) {
          post(st, st->cur);
          st->cur.clear();
          if (s0 >= 0xF0) st->status = 0;  // system common ends running status
        }
      }
    }
  }

  std::shared_ptr<Shared> fSh;
  OSStatus fErr = noErr;
  MIDIClientRef fClient = 0;
  MIDIPortRef fIn = 0, fIn2 = 0, fOut = 0;
  MIDIEndpointRef fSelfOut = 0, fSelfIn = 0;   // "Fortuan": the source others read, the destination they write to
  std::atomic<InState*> fSelfState{nullptr};
  std::atomic<bool> fSelfOpen{false};
  std::map<std::string, std::pair<MIDIEndpointRef, InState*>> fOpenIn;
  std::map<std::string, MIDIEndpointRef> fOpenOut;
  std::mutex fOutM;
};

}  // namespace

std::unique_ptr<MidiSystem> makePlatformMidi() { return std::make_unique<CoreMidi>(); }

}  // namespace fn::ctl
