// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NUI stage 12): Windows MIDI for ctl::MidiSystem. WinMM lists the ports, on every Windows, so names and saved
// choices stay as they are. Each port that Windows MIDI Services has too (midi_services.h, Windows 11 25H2 and later) is opened there:
// exact times in and out, MIDI 2.0. The others, and every port on an older Windows, are opened by WinMM. The service takes a moment
// to start, so ports opened before that move over when it runs. Both call back on a thread of their own;
// messages go into a small queue and a message-only window on the UI thread drains it at once (PostMessage), so the app
// handles them on the UI thread. Hot-plug: RegisterDeviceNotification on that window; a device change rescans after
// 0.4 s (WinMM's list lags the notification). Ports are named by their WinMM name ("#2" for a second one).
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dbt.h>
#include <mmsystem.h>

#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <vector>

#include "ctl/direct.h"
#include "ctl/midi.h"
#include "ctl/pad_light_sender.h"
#include "platform/win/midi_services.h"

#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "runtimeobject.lib")

namespace fn::ctl {
namespace {

constexpr UINT kDrain = WM_APP + 41;
constexpr UINT kServices = WM_APP + 42;
constexpr UINT_PTR kRescan = 41;

std::string narrow(const wchar_t* w) {
  char b[256];
  const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, b, sizeof b, nullptr, nullptr);
  return n > 0 ? std::string(b) : std::string();
}

class WinMidi;

struct InCtx {
  WinMidi* sys;
  std::string id;
  HMIDIIN h = nullptr;
  MIDIHDR hdr{};
  std::vector<char> buf = std::vector<char>(1024);
};

class WinMidi : public MidiSystem {
 public:
  WinMidi() {
    WNDCLASSW wc{};
    wc.lpfnWndProc = &WinMidi::proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"FortuanMidiSink";
    RegisterClassW(&wc);
    fWnd = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    SetWindowLongPtrW(fWnd, GWLP_USERDATA, (LONG_PTR)this);
    DEV_BROADCAST_DEVICEINTERFACE_W f{};
    f.dbcc_size = sizeof f;
    f.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
    fNotify = RegisterDeviceNotificationW(fWnd, &f, DEVICE_NOTIFY_WINDOW_HANDLE | DEVICE_NOTIFY_ALL_INTERFACE_CLASSES);
    fNew = std::make_unique<wms::Services>(
        [this](const std::string& id, std::vector<MidiIn>& in, int64_t at) { for (MidiIn& m : in) queue(id, std::move(m), at); },
        [w = fWnd] { PostMessageW(w, kServices, 0, 0); });
    fLights = std::make_unique<PadLightSender>([this](const std::string& id, const uint8_t* b, size_t n) { write(id, b, n, true); });
  }
  ~WinMidi() override {
    direct->lamp(nullptr);
    fLights.reset();
    fNew.reset();
    for (auto& [id, c] : fIn) stopIn(*c);
    for (auto& [id, out] : fOut) stopOut(out);
    if (fNotify) UnregisterDeviceNotification(fNotify);
    SetWindowLongPtrW(fWnd, GWLP_USERDATA, 0);
    DestroyWindow(fWnd);
  }
  std::string name() const override { return "Windows MIDI"; }

  std::vector<MidiPort> ports() override {
    std::vector<MidiPort> r;
    for (Listed& l : list()) r.push_back(std::move(l.port));
    return r;
  }

  bool open(const std::string& id) override {
    if (isOpen(id)) return true;
    const Listed l = listed(id);
    return !l.port.id.empty() && (openNew(l) || openOld(l));
  }
  void close(const std::string& id) override {
    if (id.rfind("out:", 0) == 0) flushPadLights();
    fNew->close(id);
    fLeft.erase(id);
    closeOld(id);
  }
  bool sendAt(const std::string& outId, const uint8_t* b, size_t n, int64_t atNs) override { return fNew->has(outId) && fNew->send(outId, b, n, atNs); }
  void sendPadLight(const std::string& outId, const uint8_t* b, size_t n) override { fLights->push(outId, b, n); }
  void flushPadLights() override { fLights->flush(); }
  bool send(const std::string& outId, const uint8_t* b, size_t n) override { return write(outId, b, n, false); }

 private:
  bool write(const std::string& outId, const uint8_t* b, size_t n, bool hitLight) {
    if (fNew->has(outId)) return fNew->send(outId, b, n, 0);
    std::lock_guard<std::mutex> g(fOutM);
    auto it = fOut.find(outId);
    if (it == fOut.end() || !n) return false;
    Out& out = it->second;
    if (b[0] != 0xF0) {
      DWORD m = b[0] | (n > 1 ? b[1] << 8 : 0) | (n > 2 ? b[2] << 16 : 0);
      return midiOutShortMsg(out.handle, m) == MMSYSERR_NOERROR;
    }
    reap(out);
    // Drop optional hit lights under load. A normal paint caches its output and only sends changes.
    if (hitLight && out.pending.size() >= 64) return false;
    auto packet = std::make_unique<SysEx>();
    packet->bytes.assign(b, b + n);
    MIDIHDR& h = packet->header;
    h.lpData = packet->bytes.data();
    h.dwBufferLength = (DWORD)n;
    out.pending.push_back(std::move(packet));
    if (midiOutPrepareHeader(out.handle, &h, sizeof h) != MMSYSERR_NOERROR) {
      out.pending.pop_back();
      return false;
    }
    const bool ok = midiOutLongMsg(out.handle, &h, sizeof h) == MMSYSERR_NOERROR;
    for (int i = 0; ok && !(h.dwFlags & MHDR_DONE) && i < 200; i++) Sleep(0);  // a display line takes well under 1 ms on USB
    reap(out);  // a busy driver can still own the header after the wait
    return ok;
  }

  struct SysEx { std::vector<char> bytes; MIDIHDR header{}; };
  struct Out { HMIDIOUT handle = nullptr; std::vector<std::unique_ptr<SysEx>> pending; };
  static void reap(Out& out) {
    std::erase_if(out.pending, [&](const auto& packet) {
      return midiOutUnprepareHeader(out.handle, &packet->header, sizeof(MIDIHDR)) == MMSYSERR_NOERROR;
    });
  }
  static void stopOut(Out& out) {
    reap(out);
    if (!out.pending.empty()) {
      midiOutReset(out.handle);
      reap(out);
    }
    if (midiOutClose(out.handle) != MMSYSERR_NOERROR)
      for (auto& packet : out.pending) (void)packet.release();  // the driver can still own these packets
  }

  struct Listed { MidiPort port; UINT number = 0; std::wstring name; };  // the number and name WinMM gives it

  std::vector<Listed> list() {
    std::vector<Listed> r;
    std::map<std::string, int> seen;
    auto add = [&](UINT number, const wchar_t* name, bool input) {
      const std::string way = input ? "in:" : "out:";
      MidiPort p;
      p.name = narrow(name);
      if (const int c = ++seen[way + p.name]; c > 1) p.name += " #" + std::to_string(c);
      p.id = way + p.name;
      p.input = input;
      r.push_back({std::move(p), number, name});
    };
    for (UINT i = 0, n = midiInGetNumDevs(); i < n; i++) {
      MIDIINCAPSW caps{};
      if (midiInGetDevCapsW(i, &caps, sizeof caps) == MMSYSERR_NOERROR) add(i, caps.szPname, true);
    }
    for (UINT i = 0, n = midiOutGetNumDevs(); i < n; i++) {
      MIDIOUTCAPSW caps{};
      if (midiOutGetDevCapsW(i, &caps, sizeof caps) != MMSYSERR_NOERROR) continue;
      if (caps.wTechnology == MOD_SWSYNTH) continue;  // the Microsoft GS Wavetable Synth is not a controller. It keeps its number, mostly 0
      add(i, caps.szPname, false);
    }
    return r;
  }
  Listed listed(const std::string& id) {
    for (Listed& l : list()) if (l.port.id == id) return std::move(l);
    return {};
  }
  bool isOpen(const std::string& id) {
    if (fNew->has(id) || fIn.count(id)) return true;
    std::lock_guard<std::mutex> g(fOutM);
    return fOut.count(id) > 0;
  }

  bool openNew(const Listed& l) {
    if (!fNew->ready()) return false;
    const wms::Place at = fNew->find(l.port.input, l.number, l.name);
    return !at.endpoint.empty() && fNew->open(l.port.id, l.port.input, at);
  }
  bool openOld(const Listed& l) {
    const std::string& id = l.port.id;
    if (!l.port.input) {
      HMIDIOUT h = nullptr;
      if (midiOutOpen(&h, l.number, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) return false;
      std::lock_guard<std::mutex> g(fOutM);  // the clock sender thread sends too
      fOut[id].handle = h;
      return true;
    }
    auto c = std::make_unique<InCtx>();
    c->sys = this;
    c->id = id;
    if (midiInOpen(&c->h, l.number, (DWORD_PTR)&WinMidi::inProc, (DWORD_PTR)c.get(), CALLBACK_FUNCTION) != MMSYSERR_NOERROR) return false;
    c->hdr.lpData = c->buf.data();
    c->hdr.dwBufferLength = (DWORD)c->buf.size();
    midiInPrepareHeader(c->h, &c->hdr, sizeof c->hdr);
    midiInAddBuffer(c->h, &c->hdr, sizeof c->hdr);
    midiInStart(c->h);
    fIn[id] = std::move(c);
    return true;
  }
  void closeOld(const std::string& id) {
    if (auto i = fIn.find(id); i != fIn.end()) { stopIn(*i->second); fIn.erase(i); }
    std::lock_guard<std::mutex> g(fOutM);
    if (auto o = fOut.find(id); o != fOut.end()) { stopOut(o->second); fOut.erase(o); }
  }
  void forget() {  // what was open and is not there any more: plugged in again it is opened anew
    std::set<std::string> gone = fNew->ids();
    for (auto& [id, c] : fIn) gone.insert(id);
    {
      std::lock_guard<std::mutex> g(fOutM);
      for (auto& [id, h] : fOut) gone.insert(id);
    }
    for (const Listed& l : list()) gone.erase(l.port.id);
    for (const std::string& id : gone) close(id);
  }
  // The service runs now, or a device came: what WinMM holds and the service has too moves over. Each port is asked for once
  void moveOver() {
    if (!fNew->ready()) return;
    for (const Listed& l : list()) {
      const std::string& id = l.port.id;
      if (fNew->has(id) || !isOpen(id) || fLeft.count(id)) continue;
      const wms::Place at = fNew->find(l.port.input, l.number, l.name);
      if (at.endpoint.empty()) continue;
      if (!l.port.input) flushPadLights();
      closeOld(id);
      if (fNew->open(id, l.port.input, at)) continue;
      fLeft.insert(id);
      openOld(l);
    }
  }
  void stopIn(InCtx& c) {
    midiInStop(c.h);
    midiInReset(c.h);
    midiInUnprepareHeader(c.h, &c.hdr, sizeof c.hdr);
    midiInClose(c.h);
  }
  void queue(const std::string& id, std::vector<uint8_t> b) { queue(id, MidiIn{std::move(b), {}, {}, {}}, midiNowNs()); }
  void queue(const std::string& id, MidiIn m, int64_t at) {
    {
      direct->play(id, m);  // first: the sound, then the app
      std::lock_guard<std::mutex> g(fQm);
      fQ.push_back({id, std::move(m), at});
    }
    PostMessageW(fWnd, kDrain, 0, 0);
  }
  void drain() {
    std::vector<Msg> q;
    {
      std::lock_guard<std::mutex> g(fQm);
      q.swap(fQ);
    }
    for (Msg& m : q)
      if (fIn.count(m.id) || fNew->has(m.id)) deliver(m.id, m.m, m.at);
  }
  static void CALLBACK inProc(HMIDIIN h, UINT msg, DWORD_PTR inst, DWORD_PTR p1, DWORD_PTR) {
    auto* c = (InCtx*)inst;
    if (msg == MIM_DATA) {
      const uint8_t s = p1 & 0xFF;
      if (s >= 0xF8) {  // real time: only clock / start / continue / stop are used (onSync)
        if (s == 0xF8 || s == 0xFA || s == 0xFB || s == 0xFC) c->sys->queue(c->id, {s});
        return;
      }
      if (s == 0xF1 || s == 0xF3) { c->sys->queue(c->id, {s, uint8_t((p1 >> 8) & 0x7F)}); return; }
      c->sys->queue(c->id, {s, uint8_t((p1 >> 8) & 0x7F), uint8_t((p1 >> 16) & 0x7F)});  // the hub reads only the bytes a message has
    } else if (msg == MIM_LONGDATA) {
      auto* hd = (MIDIHDR*)p1;
      if (hd->dwBytesRecorded) c->sys->queue(c->id, std::vector<uint8_t>(hd->lpData, hd->lpData + hd->dwBytesRecorded));
      if (hd->dwBytesRecorded) midiInAddBuffer(h, hd, sizeof *hd);  // 0 bytes = the input is being reset
    }
  }
  static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    auto* s = (WinMidi*)GetWindowLongPtrW(w, GWLP_USERDATA);
    if (s && m == kDrain) { s->drain(); return 0; }
    if (s && m == kServices) { s->moveOver(); return 0; }
    if (s && m == WM_DEVICECHANGE && (wp == DBT_DEVICEARRIVAL || wp == DBT_DEVICEREMOVECOMPLETE)) {
      SetTimer(w, kRescan, 400, nullptr);
      return TRUE;
    }
    if (s && m == WM_TIMER && wp == kRescan) {
      KillTimer(w, kRescan);
      s->forget();
      if (s->onPortsChanged) s->onPortsChanged();
      s->moveOver();
      return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
  }

  HWND fWnd = nullptr;
  HDEVNOTIFY fNotify = nullptr;
  std::map<std::string, std::unique_ptr<InCtx>> fIn;
  std::map<std::string, Out> fOut;
  std::mutex fOutM;
  std::mutex fQm;
  struct Msg { std::string id; MidiIn m; int64_t at; };
  std::vector<Msg> fQ;
  std::unique_ptr<wms::Services> fNew;  // Windows MIDI Services
  std::unique_ptr<PadLightSender> fLights;
  std::set<std::string> fLeft;          // ports it had and could not open: they stay with WinMM
};

}  // namespace

std::unique_ptr<MidiSystem> makePlatformMidi() { return std::make_unique<WinMidi>(); }

}  // namespace fn::ctl
