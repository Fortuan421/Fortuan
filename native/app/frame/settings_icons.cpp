// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: an icon for every row of Settings (Ilja's pick, 31 Dec 2026, Refine the Screen "an icon on every row"): the
// small column left of a row says what the row is about, never its value, which the control beside it says already. The rows
// here have no picture of their own in settings_pics.cpp, or only numbers there. settings_test fails on a row without one,
// so a new row needs a picture there or an icon here.
#include <map>

#include "frame/settings_look.h"
#include "frame/settings_pen.h"

namespace fn::frame {
using namespace pics;
namespace {

using Icon = void (*)(const P&);

void screen(const P& p, float X = 0, float s = 1) {  // a screen on its foot
  p.frame(X - 14 * s, -11 * s, 28 * s, 17 * s, p.hi, 2);
  p.line(X, 6 * s, X, 10 * s, p.hi);
  p.line(X - 5 * s, 10.5f * s, X + 5 * s, 10.5f * s, p.hi, 1.6f);
}
void pad(const P& p) {  // a trackpad
  p.frame(-16, -11, 32, 22, p.hi, 3);
}
void mouse(const P& p, float X = 0) {
  p.frame(X - 7, -11, 14, 22, p.hi, 7);
  p.line(X, -7, X, -3, p.acc, 2);
}
void keyboard(const P& p, float X = -17, float W = 34) {
  p.frame(X, -8, W, 16, p.hi, 2.5f);
  for (int j = 0; j < 2; ++j) for (float q = X + 5; q < X + W - 3; q += 5) p.dot(q, -3.5f + j * 4, 1, p.lo);
  p.line(X + 9, 4.5f, X + W - 9, 4.5f, p.lo, 1.6f);
}
void faster(const P& p, float X, float Y, SkColor col) {  // two chevrons
  for (float q : {0.f, 5.f}) p.poly({{X + q, Y - 4}, {X + q + 4, Y}, {X + q, Y + 4}}, col, 1.7f);
}
void lock(const P& p, float X, bool open = false) {
  p.box(X - 7, -1, 14, 11, p.hi, 2);
  p.arc(X, -2, 4.5f, open ? 160 : 180, open ? 150 : 180, p.hi, 1.7f);
  if (!open) { p.line(X - 4.5f, -2, X - 4.5f, 0, p.hi, 1.7f); p.line(X + 4.5f, -2, X + 4.5f, 0, p.hi, 1.7f); }
  p.dot(X, 4.5f, 1.7f, p.dsp);
}
void battery(const P& p, float X, float fill) {
  p.frame(X - 11, -6, 21, 12, p.hi, 2);
  p.box(X + 11, -2.5f, 2.5f, 5, p.hi, 1);
  p.box(X - 9, -4, 17 * fill, 8, p.ok, 1);
}
void cloudAt(const P& p, float X, float Y, SkColor col) {
  p.dot(X - 6, Y + 1, 4.5f, col);
  p.dot(X, Y - 3, 6, col);
  p.dot(X + 6.5f, Y + 1, 4.5f, col);
  p.box(X - 7, Y, 14.5f, 5.5f, col, 1);
}
void plugIn(const P& p, int n) {  // a plug-in: a plug, and one to four pins that tell the four kinds apart
  p.box(-9, -4, 18, 12, p.hi, 2.5f);
  for (int i = 0; i < n; ++i) p.line((i - (n - 1) / 2.f) * 4.6f, -10, (i - (n - 1) / 2.f) * 4.6f, -4, p.acc, 2);
  p.line(0, 8, 0, 12, p.hi, 1.8f);
}
void ceilingAt(const P& p, float y, SkColor line) {  // peaks held under a line
  p.line(-17, y, 17, y, line, 1.5f);
  for (int i = 0; i < 8; ++i) { const float h = 4 + 13 * std::fabs(std::sin(i * 1.3f + 0.7f)), top = std::max(y + 2, 11 - h); p.box(-15.5f + i * 4, top, 2.4f, 11 - top, p.hi, 1); }
}
void upTo(const P& p) {  // few samples become many
  for (int i = 0; i < 3; ++i) { const float h = 5 + i * 3; p.line(-16 + i * 5, 10, -16 + i * 5, 10 - h, p.lo, 1.6f); p.dot(-16 + i * 5, 10 - h, 1.6f, p.lo); }
  for (int i = 0; i < 7; ++i) { const float h = 6 + 11 * std::sin(i * 0.52f); p.line(1 + i * 2.8f, 10, 1 + i * 2.8f, 10 - h, p.acc, 1.3f); }
}
void bits(const P& p, SkColor col) {  // a wave in steps
  p.poly({{-17, 3}, {-12, 3}, {-12, -4}, {-7, -4}, {-7, -9}, {-1, -9}, {-1, -2}, {4, -2}, {4, 5}, {9, 5}, {9, 9}, {14, 9}, {14, 3}, {17, 3}}, col, 1.6f);
}
void discs(const P& p) {  // undo steps kept: arrows back over a stack
  for (int i = 0; i < 3; ++i) p.box(-14, 1 + i * 4, 28, 2.6f, i ? p.lo : p.hi, 1);
  p.arc(1, -4, 6, 180, 180, p.acc, 1.7f);
  p.poly({{-8.5f, -6.5f}, {-5, -3}, {-1.5f, -6.5f}}, p.acc, 1.7f);
}
void clickBars(const P& p, float a, float b, float c, int lit) {  // accent, beat, between: the lit one is the row's
  const float h[5] = {a, c, b, c, b};
  const int kind[5] = {0, 2, 1, 2, 1};
  for (int i = 0; i < 5; ++i) p.box(-15 + i * 7, 10 - h[i], 3.6f, h[i], kind[i] == lit ? p.acc : p.lo, 1.5f);
}
void barsRow(const P& p, int mask, bool sound) {  // four bars, some with the click, some silent
  for (int i = 0; i < 4; ++i) {
    const bool on = mask >> i & 1;
    p.frame(-18 + i * 9.3f, -6, 8, 12, on == sound ? p.acc : p.lo, 1.5f, 1.2f);
    if (on) p.dot(-14 + i * 9.3f, 0, 1.9f, on == sound ? p.acc : p.lo);
  }
}
void strip(const P& p) {  // a Mixer channel, quiet: what the row is about is drawn over it
  p.frame(-10, -12.5f, 20, 25, p.lo, 2, 1.1f);
}
void fader(const P& p, float X, SkColor col) { p.line(X, -11, X, 11, p.lo, 1.6f); p.box(X - 4.5f, -4, 9, 5, col, 1.2f); }
void meter(const P& p, float X, float h, SkColor col) { p.box(X, -11, 4, 22, p.dim(p.lo, 0.5f), 1); p.box(X, 11 - h, 4, h, col, 1); }
void keycap(const P& p, float X, float Y, float W, SkColor col) { p.frame(X - W / 2, Y - 5.5f, W, 11, col, 2.5f); }
void eye(const P& p, SkColor col) {
  SkPathBuilder b;
  b.moveTo(p.cx - 14, p.cy).quadTo(p.cx, p.cy - 14, p.cx + 14, p.cy).quadTo(p.cx, p.cy + 14, p.cx - 14, p.cy).close();
  p.c->drawPath(b.detach(), P::pen(col, 1.5f));
  p.dot(0, 0, 3.6f, col);
}
void gaugeAt(const P& p, float deg) {
  p.arc(0, 5, 12, 180, 180, p.lo, 2.4f);
  p.arc(0, 5, 12, 180, deg, p.acc, 2.4f);
  const float a = (180 + deg) * 3.14159f / 180;
  p.line(0, 5, std::cos(a) * 9, 5 + std::sin(a) * 9, p.hi, 1.7f);
  p.dot(0, 5, 2, p.hi);
}
void loopSign(const P& p, float a, float b, SkColor col) {  // a loop's band with a flag at each end
  p.box(a, -9, b - a, 5, p.dim(col, 0.45f), 0);
  p.line(a, -9, a, 10, col, 1.5f);
  p.line(b, -9, b, 10, col, 1.5f);
}

const std::map<std::string, Icon>& icons() {
  static const std::map<std::string, Icon> m = {
      // ---- general, help
      {"general.sendSearches", [](const P& p) { p.magnifier(-7, -3, 6, p.hi); p.arrow(6, 5, 16, -5, p.acc); }},
      {"share.how", [](const P& p) { for (int k = 0; k < 4; ++k) p.box(-16 + k * 4.6f, 9 - (k * 7 % 11 + 5), 3, k * 7 % 11 + 5, p.hi, 1); p.arrow(4, 0, 17, 0, p.acc); }},
      {"help.learned", [](const P& p) { p.sheet(-13, -10); for (int k = 0; k < 4; ++k) p.box(-9 + k * 4.6f, 6 - (k * 7 % 11 + 3), 3, k * 7 % 11 + 3, p.acc, 1); }},
      {"crash.reports", [](const P& p) { p.sheet(-15, -10); p.line(-7.5f, -5, -7.5f, 2, p.rec, 2); p.dot(-7.5f, 6, 1.4f, p.rec); p.arrow(5, 0, 17, 0, p.acc); }},
      {"trouble.auto", [](const P& p) { p.sheet(-15, -10); p.poly({{-13, 5}, {-10, 1}, {-7, 4}, {-3, -2}}, p.acc, 1.5f); p.arrow(5, 0, 17, 0, p.acc); }},
      {"developer.teach", [](const P& p) { p.sheet(-13, -11, 17, 22); p.dot(9, -4, 4.5f, p.hi); p.line(3, 10, 15, 10, p.acc, 2); }},
      {"developer.useLog", [](const P& p) { p.sheet(-13, -11, 17, 22); for (int i = 0; i < 3; ++i) p.line(-9, -5 + i * 5, 0, -5 + i * 5, p.lo, 1.4f); p.dot(11, 0, 4.5f, p.rec); }},
      {"help.setup", [](const P& p) { for (int i = 0; i < 3; ++i) { p.check(-11, -7 + i * 7, 2.6f, p.ok); p.line(-4, -7 + i * 7, 14, -7 + i * 7, p.hi, 1.8f); } }},
      {"help.benchmarkLight", [](const P& p) { gaugeAt(p, 70); }},
      {"help.heatTest", [](const P& p) { p.line(-5, -10, -5, 3, p.hi, 5); p.dot(-5, 6, 5, p.hi); p.line(-5, -3, -5, 5, p.rec, 2.2f); p.dot(-5, 6, 2.8f, p.rec); for (int i = 0; i < 3; ++i) p.line(4, -8 + i * 5, 9, -8 + i * 5, p.lo); }},
      {"energy.mode", [](const P& p) { battery(p, 0, 0.35f); }},
      {"energy.now", [](const P& p) { gaugeAt(p, 45); }},
      // ---- screen, pointer, layout
      {"screen.fringe", [](const P& p) { p.box(-9, -8, 18, 1.8f, p.ok, 0.5f); p.box(-9, -6, 18, 12, p.hi, 1); p.box(-9, 6.2f, 18, 1.8f, p.rec, 0.5f); }},
      {"arrange.boxFill", [](const P& p) { p.rows(-13, -7, 26, 4, 3, 1, false); p.box(-5, -9, 11, 18, p.dim(p.acc, 0.35f), 1.5f); p.poly({{-5, -9}, {6, -9}, {6, 9}, {-5, 9}, {-5, -9}}, p.acc, 1.2f); }},
      {"screen.kind", [](const P& p) { screen(p); for (int i = 0; i < 3; ++i) p.box(-9 + i * 6.5f, -7, 4.5f, 9, i == 0 ? p.rec : i == 1 ? p.ok : p.trk, 1); }},
      {"pointer.tool", [](const P& p) { p.pointer(-12, -7, p.hi); p.line(4, 8, 14, -6, p.acc, 3); p.dot(4, 8, 1.2f, p.hi); }},
      {"pointer.toolSize", [](const P& p) { p.pointer(-14, 0, p.lo); p.c->save(); p.c->translate(p.cx, p.cy); p.c->scale(1.7f, 1.7f); p.c->translate(-p.cx, -p.cy); p.pointer(1, -6, p.hi); p.c->restore(); }},
      {"pointer.toolColour", [](const P& p) { p.pointer(-14, -6, p.hi); p.dot(4, -4, 3.6f, p.org); p.dot(12, -4, 3.6f, p.trk); p.dot(8, 4, 3.6f, p.acc); }},
      {"pointer.clicks", [](const P& p) { p.pointer(-1, 0, p.hi); p.ring(-1, 0, 5, p.acc); p.ring(-1, 0, 10, p.dim(p.acc)); }},
      {"pointer.guide", [](const P& p) { p.line(-3, -12, -3, 12, p.acc, 1.4f); p.pointer(-3, -2, p.hi); }},
      {"pointer.text", [](const P& p) { p.pointer(-15, -6, p.hi); p.frame(-3, -5, 19, 10, p.acc, 2); p.line(1, 0, 12, 0, p.acc, 1.8f); }},
      {"pointer.hideOnDials", [](const P& p) { p.ring(-7, 0, 8, p.hi, 1.8f); p.line(-7, 0, -3, -5, p.acc, 1.8f); p.pointer(7, -5, p.dim(p.lo)); p.line(5, 8, 18, -8, p.hi, 1.5f); }},
      {"pointer.arrowAgain", [](const P& p) { p.line(-15, 6, -7, -6, p.lo, 3); p.arrow(-4, 0, 4, 0, p.acc); p.pointer(9, -6, p.hi); }},
      {"look.hdr", [](const P& p) { screen(p); p.dot(0, -2.5f, 3, p.org); for (int i = 0; i < 8; ++i) { const float a = i * 0.785f; p.line(std::cos(a) * 5, -2.5f + std::sin(a) * 5, std::cos(a) * 7.5f, -2.5f + std::sin(a) * 7.5f, p.org, 1.3f); } }},
      {"glass", [](const P& p) { p.rows(-18, -9, 36, 3, 5, 2, false); p.box(-7, -11, 22, 20, withAlpha(p.t.panel, 0.55f), 2.5f); p.frame(-7, -11, 22, 20, p.acc, 2.5f); }},
      {"layout.order", [](const P& p) { for (int i = 0; i < 3; ++i) p.box(-16, -10 + i * 7.5f, 22, 5, i == 1 ? p.acc : p.lo, 1.5f); p.arrow(13, 0, 13, -10, p.hi); p.arrow(13, 0, 13, 10, p.hi); }},
      {"layout.headersRight", [](const P& p) { p.win(); p.rows(-18, -6, 28, 3, 4, 2, false); p.box(12, -7, 6, 18, p.acc, 1); }},
      {"analyser.withEq", [](const P& p) { p.bars(-16, 4, 9, 4, 2.4f, p.lo, 10); p.wave(-17, 17, -4, 5, 1, p.acc, 1.8f); }},
      // ---- audio
      {"audio.output", [](const P& p) { p.speaker(-11, 0, 14, p.hi); p.arc(0, 0, 5, -50, 100, p.acc); p.arc(0, 0, 10, -50, 100, p.dim(p.acc, 0.7f)); }},
      {"audio.input", [](const P& p) { p.mic(0, 1, 11, p.hi); }},
      {"audio.sampleRate", [](const P& p) { p.wave(-17, 17, 0, 9, 1, p.lo, 1.3f); for (int i = 0; i < 9; ++i) p.dot(-17 + i * 4.25f, -std::sin(i / 8.f * 6.2832f) * 9, 1.8f, p.acc); }},
      {"audio.buffer", [](const P& p) { for (int i = 0; i < 4; ++i) p.box(-17 + i * 6, -6, 4.4f, 12, i < 3 ? p.acc : p.lo, 1); p.arrow(9, 0, 17, 0, p.hi); }},
      {"audio.cards", [](const P& p) { for (int i = 0; i < 2; ++i) { p.frame(-16, -11 + i * 12, 32, 10, p.hi, 2); p.dot(-10, -6 + i * 12, 2.2f, p.acc); p.dot(-3, -6 + i * 12, 2.2f, p.acc); p.line(5, -6 + i * 12, 12, -6 + i * 12, p.lo, 1.8f); } }},
      {"audio.ceiling", [](const P& p) { ceilingAt(p, -8, p.rec); }},
      {"audio.headroom", [](const P& p) { ceilingAt(p, 1, p.lo); p.arrow(0, -2, 0, -11, p.acc); }},
      {"general.dailyRunCount", [](const P& p) { p.frame(-16, -10, 20, 20, p.hi, 2); p.text("1", -6, 5, 13, p.acc, true); p.arrow(7, 0, 16, 0, p.lo, 2.4f); }},
      {"head.correct", [](const P& p) { p.arc(0, 0, 13, 180, 180, p.hi); p.frame(-16, -1, 8, 14, p.acc, 1); p.frame(8, -1, 8, 14, p.acc, 1); }},
      {"room.correct", [](const P& p) { p.frame(-17, -11, 34, 22, p.lo, 1); p.speaker(-14, 0, 9, p.hi); for (float r : {4.f, 8.f}) p.arc(-7, 0, r, -45, 90, p.acc); p.mic(11, 0, 7, p.hi); }},
      {"capture.sound", [](const P& p) { p.bars(-17, 0, 6, 4, 2.4f, p.hi, 14); p.ring(13, 0, 4.5f, p.rec); p.dot(13, 0, 2.2f, p.rec); }},
      // ---- plug-ins, midi
      {"plugins.vst3", [](const P& p) { plugIn(p, 3); }},
      {"plugins.clap", [](const P& p) { plugIn(p, 2); }},
      {"plugins.lv2", [](const P& p) { plugIn(p, 4); }},
      {"plugins.au", [](const P& p) { plugIn(p, 1); }},
      {"midi.capQuantize", [](const P& p) { for (int i = 0; i < 4; ++i) p.line(-15 + i * 10, -11, -15 + i * 10, 11, p.lo, 1); p.box(-15, -8, 9, 4.5f, p.acc, 1); p.box(-5, -1.5f, 9, 4.5f, p.acc, 1); p.box(5, 5, 9, 4.5f, p.acc, 1); }},
      {"midi.pushHold", [](const P& p) { p.pads(-17, -9, 2, 2, 8, 2, [&p](int i, int j) { return i == 0 && j == 0 ? p.acc : p.lo; }); p.clock(10, 0, 7, p.hi); }},
      {"midi.countWhen", [](const P& p) { for (int i = 0; i < 4; ++i) p.dot(-16 + i * 5.5f, 0, 1.9f, p.acc); p.poly({{7, -6}, {17, 0}, {7, 6}}, p.hi, 1, true); }},
      {"midi.clickVolume", [](const P& p) { p.metro(-8, 0, p.hi, p.dsp); p.speaker(3, 0, 9, p.acc); p.arc(9, 0, 6, -45, 90, p.acc); }},
      {"midi.clickSound", [](const P& p) { p.metro(-8, 0, p.hi, p.dsp); p.line(8, 9, 8, -7, p.acc, 1.6f); p.dot(5.4f, 8.4f, 2.8f, p.acc); p.line(8, -7, 14, -4, p.acc, 1.8f); }},
      {"midi.clickRhythm", [](const P& p) { for (float X : {-9.f, 0.f, 9.f}) { p.dot(X - 2.4f, 7, 2.6f, p.hi); p.line(X, 7, X, -7, p.hi, 1.5f); } p.line(-9, -7, 9, -7, p.acc, 2.6f); }},
      {"midi.clickAccent", [](const P& p) { clickBars(p, 20, 13, 7, 0); }},
      {"midi.clickBeat", [](const P& p) { clickBars(p, 20, 13, 7, 1); }},
      {"midi.clickBetween", [](const P& p) { clickBars(p, 20, 13, 7, 2); }},
      {"midi.clickPitch", [](const P& p) { p.metro(-8, 0, p.hi, p.dsp); p.arrow(9, 1, 9, -10, p.acc); p.arrow(9, 1, 9, 10, p.acc); }},
      {"midi.clickMute", [](const P& p) { barsRow(p, 0b0011, false); }},
      {"midi.clickEvery", [](const P& p) { barsRow(p, 0b0011, true); }},
      {"midi.tapWhole", [](const P& p) { p.pointer(-3, -1, p.hi); p.ring(-3, -1, 6, p.acc); p.line(9, 8, 16, 8, p.acc, 1.8f); p.line(-17, 8, -10, 8, p.acc, 1.8f); }},
      // ---- song, recording, automation
      {"arrange.loopAt", [](const P& p) { loopSign(p, -2, 14, p.org); p.playhead(-10, -11, 11, p.hi); p.arrow(-8, 4, -3, 4, p.acc); }},
      {"arrange.loopLength", [](const P& p) { loopSign(p, -14, 14, p.org); p.arrow(0, 4, -11, 4, p.hi); p.arrow(0, 4, 11, 4, p.hi); }},
      {"arrange.loopStart", [](const P& p) { loopSign(p, -14, 5, p.org); p.clock(12, 4, 5.5f, p.hi); }},
      {"arrange.partFlags", [](const P& p) { p.line(-14, -11, -14, 11, p.org, 1.5f); p.poly({{-14, -11}, {-3, -11}, {-6, -7}, {-3, -3}, {-14, -3}}, p.org, 1, true); p.line(4, -11, 4, 11, p.acc, 1.5f); p.poly({{4, -11}, {15, -11}, {12, -7}, {15, -3}, {4, -3}}, p.acc, 1, true); }},
      {"arrange.phHead", [](const P& p) { p.box(-18, -11, 36, 6, p.dim(p.lo), 1); p.poly({{-5, -11}, {5, -11}, {5, -6}, {0, -2}, {-5, -6}}, p.acc, 1, true); p.line(0, -2, 0, 11, p.hi, 1.5f); }},
      {"rec.fixedBars", [](const P& p) { p.dot(-12, 0, 4.5f, p.rec); p.line(-5, 0, 5, 0, p.lo, 1.8f); p.box(7, -4.5f, 9, 9, p.hi, 1.5f); }},
      {"automation.mode", [](const P& p) { p.poly({{-17, 6}, {-8, 6}, {0, -5}, {8, -5}}, p.acc, 1.8f); p.dot(-8, 6, 2.2f, p.hi); p.dot(0, -5, 2.2f, p.hi); p.dot(11, -5, 3, p.rec); }},
      {"automation.glide", [](const P& p) { p.line(-17, 7, 17, 7, p.lo, 1.1f); SkPathBuilder b; b.moveTo(p.cx - 16, p.cy - 7).lineTo(p.cx - 5, p.cy - 7).cubicTo(p.cx + 2, p.cy - 7, p.cx + 2, p.cy + 7, p.cx + 14, p.cy + 7); p.c->drawPath(b.detach(), P::pen(p.acc, 1.8f)); p.dot(-5, -7, 2.2f, p.hi); }},
      {"project.undoKeep", [](const P& p) { discs(p); }},
      {"project.newTemplate", [](const P& p) { p.sheet(-15, -10); p.arrow(3, 0, 9, 0, p.lo); p.line(14, -5, 14, 5, p.acc, 2); p.line(9.5f, 0, 18.5f, 0, p.acc, 2); }},
      {"notes.place", [](const P& p) { p.win(); for (int i = 0; i < 3; ++i) p.line(-14, -3 + i * 5, i == 2 ? 2 : 10, -3 + i * 5, p.acc, 1.8f); }},
      {"cloud.open", [](const P& p) { cloudAt(p, 0, -4, p.hi); p.frame(-16, 5, 10, 7, p.acc, 1); p.frame(6, 5, 10, 7, p.acc, 1); }},
      {"cloud.onSave", [](const P& p) { cloudAt(p, 0, -4, p.hi); p.arrow(0, 12, 0, 4, p.acc, 3.6f, 1.8f); }},
      // ---- export, upsample
      {"export.bitDepth", [](const P& p) { bits(p, p.acc); }},
      {"export.mp3", [](const P& p) { p.sheet(-16, -10); p.bars(-14, 2, 4, 3, 1.8f, p.acc, 7); p.arrow(4, -9, 4, -1, p.lo); p.arrow(4, 9, 4, 1, p.lo); p.box(9, -5, 8, 10, p.hi, 1.5f); }},
      {"export.rate", [](const P& p) { p.wave(-17, 17, 0, 9, 1, p.lo, 1.3f); for (int i = 0; i < 9; ++i) p.dot(-17 + i * 4.25f, -std::sin(i / 8.f * 6.2832f) * 9, 1.8f, p.acc); }},
      {"export.tail", [](const P& p) { for (int i = 0; i < 9; ++i) { const float h = 20 * std::exp(-i * 0.36f); p.box(-17 + i * 4, -h / 2, 2.4f, h, i < 2 ? p.hi : p.acc, 1); } }},
      {"export.loudness", [](const P& p) { meter(p, -9, 14, p.ok); meter(p, -3, 12, p.ok); p.line(-13, -2, 5, -2, p.acc, 1.6f); p.poly({{8, -2}, {14, -6}, {14, 2}}, p.acc, 1, true); }},
      {"export.normalize", [](const P& p) { p.line(-17, -10, 17, -10, p.acc, 1.5f); p.bars(-16, 3, 4, 4, 2.4f, p.lo, 6); p.bars(3, 1, 4, 4, 2.4f, p.hi, 16); }},
      {"export.ceiling", [](const P& p) { ceilingAt(p, -8, p.rec); }},
      {"file.improve", [](const P& p) { upTo(p); }},
      {"improve.rate", [](const P& p) { upTo(p); }},
      {"improve.detail", [](const P& p) { p.wave(-17, 17, 0, 8, 1, p.lo, 1.3f); p.noise(-17, 17, 0, 3, 3, p.acc); }},
      {"improve.clarity", [](const P& p) { eye(p, p.hi); p.line(9, -11, 13, -7, p.acc, 1.8f); p.line(13, -11, 9, -7, p.acc, 1.8f); }},
      {"improve.sharpen", [](const P& p) { p.poly({{-17, 9}, {-6, 9}, {-2, -10}, {2, 9}, {17, 9}}, p.acc, 1.8f); }},
      {"improve.air", [](const P& p) { for (int i = 0; i < 9; ++i) { const float h = i < 5 ? 14 - i * 1.5f : 12 - (i - 5) * 2.f; p.box(-17 + i * 4, 10 - h, 2.4f, h, i < 5 ? p.lo : p.acc, 1); } }},
      {"improve.texture", [](const P& p) { p.noise(-17, 17, -5, 4, 4, p.hi); p.noise(-17, 17, 5, 2, 2, p.acc); }},
      {"improve.warmth", [](const P& p) { SkPathBuilder b; b.moveTo(p.cx, p.cy - 12).cubicTo(p.cx + 3, p.cy - 5, p.cx + 9, p.cy - 2, p.cx + 8, p.cy + 4).cubicTo(p.cx + 7, p.cy + 13, p.cx - 7, p.cy + 13, p.cx - 8, p.cy + 4).cubicTo(p.cx - 8, p.cy, p.cx - 3, p.cy - 3, p.cx, p.cy - 12).close(); p.c->drawPath(b.detach(), P::ink(p.org)); }},
      {"improve.crunch", [](const P& p) { p.poly({{-17, 0}, {-13, -8}, {-7, -8}, {-1, 8}, {5, 8}, {11, -8}, {17, -8}}, p.org, 1.9f); }},
      {"improve.bits", [](const P& p) { bits(p, p.acc); }},
      {"improve.format", [](const P& p) { p.sheet(-16, -10); p.sheet(1, -10); p.bars(-14, 2, 4, 3, 1.8f, p.acc, 9); p.bars(3, 2, 4, 3, 1.8f, p.acc, 9); }},
      // ---- keys
      {"arrange.zoomKey", [](const P& p) { p.magnifier(-3, -3, 7, p.hi); p.line(-6, -3, 0, -3, p.acc, 1.7f); p.line(-3, -6, -3, 0, p.acc, 1.7f); }},
      {"arrange.zoomOtherKey", [](const P& p) { p.magnifier(-8, -3, 5.5f, p.hi); p.arrow(10, 0, 10, -10, p.acc); p.arrow(10, 0, 10, 10, p.acc); }},
      {"arrange.heightKey", [](const P& p) { p.box(-15, -7, 20, 5, p.lo, 1); p.box(-15, 0, 20, 10, p.trk, 1); p.arrow(12, 1, 12, 11, p.acc); p.arrow(12, 1, 12, -9, p.acc); }},
      {"arrange.sideKey", [](const P& p) { p.rows(-12, -9, 24, 2, 4, 2, false); p.arrow(0, 7, -15, 7, p.acc); p.arrow(0, 7, 15, 7, p.acc); }},
      {"keys.set", [](const P& p) { p.frame(-17, -3, 14, 12, p.hi, 2.5f); p.box(4, -3, 14, 12, p.acc, 2.5f); p.arc(0, -2, 9, 215, 105, p.hi); p.poly({{8.2f, -11}, {7.2f, -6.6f}, {2.9f, -7.6f}}, p.hi); }},
      {"keys.layout", [](const P& p) { keyboard(p); }},
      {"keyboard.shiftKeys", [](const P& p) { keycap(p, -9, 0, 14, p.hi); p.poly({{-13, 1}, {-9, -3.5f}, {-5, 1}}, p.acc, 1.6f); p.line(-9, -3, -9, 3, p.acc, 1.6f); p.line(1, 0, 5, 0, p.lo); p.line(3, -2, 3, 2, p.lo); keycap(p, 12, 0, 11, p.hi); }},
      {"tool.more", [](const P& p) { mouse(p, -8); p.pointer(6, -6, p.acc); }},
      {"picker.page", [](const P& p) { p.pads(-16, -9, 3, 2, 8, 2.5f, [&p](int i, int j) { return i == 1 && j == 0 ? p.acc : p.lo; }); p.pointer(-2, -4, p.hi); }},
      {"deck.page", [](const P& p) { for (int i = 0; i < 6; ++i) { const float X = -11 + (i % 3) * 11.f, Y = i < 3 ? -5.5f : 5.5f; p.ring(X, Y, 3.8f, i == 0 ? p.acc : p.hi, 1.4f); p.line(X, Y, X + 2, Y - 3, i == 0 ? p.acc : p.hi, 1.3f); } }},
      {"performance.speed", [](const P& p) { p.line(-16, 3, 16, 3, p.lo, 2); p.dot(7, 3, 4, p.acc); faster(p, 0, -6, p.hi); }},
      {"performance.more", [](const P& p) { p.dot(-10, 0, 2.6f, p.hi); p.dot(0, 0, 2.6f, p.hi); p.dot(10, 0, 2.6f, p.acc); }},
      {"performance.frameLimit", [](const P& p) { screen(p); faster(p, -5, -2.5f, p.acc); }},
      {"performance.mixerRate", [](const P& p) { fader(p, -11, p.hi); fader(p, -1, p.hi); faster(p, 8, 0, p.acc); }},
      {"export.format", [](const P& p) { p.sheet(-8, -11, 17, 22); p.bars(-5.5f, 3, 5, 2.6f, 1.6f, p.acc, 9); }},
      {"keyboard.keepKeys", [](const P& p) { keycap(p, -8, 0, 14, p.hi); p.check(9, 0, 5, p.ok); }},
      // ---- mixer
      {"mixer.channelNumber", [](const P& p) { strip(p); p.line(-2, -8, -3.2f, 0, p.acc, 1.5f); p.line(3, -8, 1.8f, 0, p.acc, 1.5f); p.line(-5, -5.6f, 5, -5.6f, p.acc, 1.5f); p.line(-5.6f, -2.4f, 4.4f, -2.4f, p.acc, 1.5f); }},
      {"mixer.panGhost", [](const P& p) { p.line(-17, 0, 17, 0, p.lo, 1.6f); p.dot(-8, 0, 4, p.dim(p.acc, 0.35f)); p.dot(-1, 0, 4, p.dim(p.acc, 0.6f)); p.dot(7, 0, 4.5f, p.acc); }},
      {"mixer.notes", [](const P& p) { p.sheet(-8, -11, 17, 22); for (int i = 0; i < 3; ++i) p.line(-5, -3 + i * 4.5f, 5, -3 + i * 4.5f, p.acc, 1.5f); }},
      {"mixer.clashMarks", [](const P& p) { p.ring(-5, 0, 8.5f, p.trk, 1.7f); p.ring(5, 0, 8.5f, p.org, 1.7f); p.line(0, -4, 0, 1, p.rec, 2); p.dot(0, 4.4f, 1.3f, p.rec); }},
      {"mixer.showFx", [](const P& p) { strip(p); for (int i = 0; i < 3; ++i) p.box(-7.5f, -9.5f + i * 5, 15, 3.6f, p.acc, 1); }},
      {"mixer.showSends", [](const P& p) { strip(p); for (int i = 0; i < 2; ++i) p.arrow(-6, -5 + i * 7, 15, -5 + i * 7, p.acc); }},
      {"mixer.cables", [](const P& p) { p.dot(-14, -7, 3, p.hi); p.dot(14, -7, 3, p.hi); SkPathBuilder b; b.moveTo(p.cx - 14, p.cy - 7).cubicTo(p.cx - 9, p.cy + 15, p.cx + 9, p.cy + 15, p.cx + 14, p.cy - 7); p.c->drawPath(b.detach(), P::pen(p.acc, 2)); }},
      {"mixer.showOut", [](const P& p) { strip(p); p.arrow(-5, 7, 16, 7, p.acc, 3.6f, 1.8f); }},
      {"mixer.picture", [](const P& p) { strip(p); p.box(-7.5f, -10, 15, 11, p.dsp, 1); p.bars(-6, -4.5f, 4, 3.6f, 2, p.acc, 8); }},
      {"mixer.like", [](const P& p) { for (int i = 0; i < 4; ++i) { p.frame(-18 + i * 9.4f, -11, 7.6f, 22, i == 1 ? p.acc : p.lo, 1.5f, 1.2f); p.box(-16.6f + i * 9.4f, -2 + (i % 2) * 5, 4.8f, 3, i == 1 ? p.acc : p.hi, 1); } }},
      {"mixer.fader", [](const P& p) { fader(p, -6, p.acc); meter(p, 5, 15, p.ok); }},
      {"mixer.levelShows", [](const P& p) { meter(p, -8, 15, p.ok); meter(p, -2, 13, p.ok); p.line(-9, -7, 3, -7, p.acc, 1.6f); p.line(8, -11, 8, 11, p.lo); for (int i = 0; i < 4; ++i) p.line(8, -11 + i * 7.3f, 12, -11 + i * 7.3f, p.lo); }},
      {"mixer.levelColour", [](const P& p) { for (int k = 0; k < 2; ++k) { p.box(-6 + k * 7, 3, 5, 8, p.ok, 1); p.box(-6 + k * 7, -5, 5, 7, p.org, 1); p.box(-6 + k * 7, -11, 5, 5, p.rec, 1); } }},
      {"mixer.scaleNumbers", [](const P& p) { p.line(-2, -11, -2, 11, p.hi, 1.5f); for (int i = 0; i < 7; ++i) p.line(-2, -11 + i * 3.66f, i % 3 ? 3 : 9, -11 + i * 3.66f, i % 3 ? p.lo : p.acc, 1.5f); }},
      {"mixer.showScale", [](const P& p) { meter(p, -9, 14, p.ok); for (int i = 0; i < 5; ++i) p.line(0, -11 + i * 5.5f, i % 2 ? 4 : 9, -11 + i * 5.5f, p.acc, 1.5f); }},
      {"mixer.showPan", [](const P& p) { p.line(-16, 0, 16, 0, p.lo, 1.8f); p.line(0, -4, 0, 4, p.lo, 1.4f); p.dot(6, 0, 4.5f, p.acc); }},
      {"mixer.showValue", [](const P& p) { fader(p, -7, p.hi); p.frame(2, -4.5f, 15, 9, p.acc, 2); p.line(5.5f, 0, 13.5f, 0, p.acc, 1.8f); }},
      {"mixer.showReduction", [](const P& p) { p.box(-3, -11, 6, 22, p.dim(p.lo, 0.5f), 1); p.box(-3, -11, 6, 9, p.org, 1); p.arrow(10, -10, 10, 0, p.org); }},
      {"mixer.showPeak", [](const P& p) { meter(p, -5, 12, p.ok); meter(p, 1, 9, p.ok); p.line(-8, -7, 8, -7, p.rec, 1.8f); }},
      {"mixer.showButtons", [](const P& p) { p.box(-15, -5.5f, 13, 11, p.org, 2.5f); p.box(2, -5.5f, 13, 11, p.trk, 2.5f); }},
      {"mixer.masterLoudness", [](const P& p) { meter(p, -14, 15, p.ok); meter(p, -8, 13, p.ok); p.speaker(2, 0, 10, p.hi); p.arc(9, 0, 6, -45, 90, p.acc); }},
      {"mixer.masterTruePeak", [](const P& p) { p.line(-17, -9, 17, -9, p.rec, 1.4f); p.wave(-17, 17, 3, 8, 1.5f, p.hi, 1.4f); for (int i = 0; i < 2; ++i) p.dot(-11.3f + i * 22.6f, -5, 2.2f, p.acc); }},
      {"mixer.masterTarget", [](const P& p) { p.ring(0, 0, 10, p.lo, 1.6f); p.ring(0, 0, 5.5f, p.hi, 1.6f); p.dot(0, 0, 2.2f, p.acc); }},
      {"mixer.masterCorrelation", [](const P& p) { p.ring(-5, 0, 8, p.hi, 1.6f); p.ring(5, 0, 8, p.acc, 1.6f); }},
      // ---- this computer (Fortuan OS)
      {"sys.padSpeed", [](const P& p) { pad(p); faster(p, -5, 0, p.acc); }},
      {"sys.padAccel", [](const P& p) { pad(p); p.poly({{-10, 6}, {0, 4}, {5, 0}, {9, -7}}, p.acc, 1.8f); }},
      {"sys.tap", [](const P& p) { pad(p); p.dot(0, 0, 2.6f, p.acc); p.ring(0, 0, 6, p.acc); }},
      {"sys.taps", [](const P& p) { pad(p); for (float s : {-1.f, 1.f}) { p.arc(s * 2, 0, 6, s < 0 ? 135 : -45, 90, p.acc); p.arc(s * 2, 0, 10, s < 0 ? 150 : -30, 60, p.acc); } }},
      {"sys.press", [](const P& p) { p.line(-14, 8, 14, 8, p.hi, 2.4f); p.arrow(0, -11, 0, 4, p.acc, 4.5f, 2); }},
      {"sys.feel", [](const P& p) { p.line(-14, 8, 14, 8, p.hi, 2.4f); p.wave(-13, 13, -1, 5, 3, p.acc, 1.7f); }},
      {"sys.grab", [](const P& p) { pad(p); for (int i = 0; i < 3; ++i) p.dot(-8 + i * 5, -3 + (i == 1 ? -2 : 0), 2.1f, p.acc); p.arrow(-6, 6, 9, 6, p.hi); }},
      {"sys.palm", [](const P& p) { keyboard(p, -18, 20); p.frame(5, -6, 13, 12, p.dim(p.lo), 2); p.line(5, 8, 18, -8, p.acc, 1.6f); }},
      {"sys.mouseTrack", [](const P& p) { mouse(p, -7); faster(p, 6, 0, p.acc); }},
      {"sys.mouseAccel", [](const P& p) { mouse(p, -8); p.poly({{3, 7}, {9, 5}, {13, 0}, {16, -8}}, p.acc, 1.8f); }},
      {"sys.mouseNatural", [](const P& p) { mouse(p, -8); p.arrow(9, 0, 9, -10, p.acc); p.arrow(9, 0, 9, 10, p.acc); }},
      {"sys.scrollSpeed", [](const P& p) { p.sheet(-15, -11, 16, 22); p.poly({{7, -5}, {11, -1}, {15, -5}}, p.acc, 1.7f); p.poly({{7, 1}, {11, 5}, {15, 1}}, p.acc, 1.7f); }},
      {"sys.padNatural", [](const P& p) { p.sheet(-15, -11, 16, 22); p.dot(10, 8, 2.4f, p.hi); p.arrow(10, 4, 10, -9, p.acc); }},
      {"sys.glide", [](const P& p) { for (int i = 0; i < 4; ++i) p.dot(-14 + i * (9 - i), 0, 3.4f - i * 0.4f, p.dim(p.acc, 1 - i * 0.2f)); p.arrow(8, 0, 17, 0, p.hi); }},
      {"sys.look", [](const P& p) { p.pointer(-13, -6, p.hi); p.poly({{3, -6}, {3, 4}, {6, 1.5f}, {8, 6}, {10, 5}, {8, 1}, {11.5f, 0.5f}}, p.acc, 1.3f, false, true); }},
      {"sys.lookColour", [](const P& p) { p.pointer(-14, -6, p.acc); p.dot(4, -4, 3.6f, p.org); p.dot(12, -4, 3.6f, p.trk); p.dot(8, 4, 3.6f, p.ok); }},
      {"sys.lookEdge", [](const P& p) { p.poly({{-5, -11}, {-5, 7}, {0, 2.5f}, {3.5f, 10}, {7, 8.4f}, {3.4f, 1.4f}, {9, 1}}, p.acc, 2.4f, false, true); }},
      {"sys.lookSee", [](const P& p) { p.dot(0, 0, 11, p.dim(p.acc, 0.35f)); p.pointer(-2, -5, p.hi); }},
      {"sys.pointer", [](const P& p) { p.pointer(-14, 0, p.lo); p.c->save(); p.c->translate(p.cx, p.cy); p.c->scale(1.7f, 1.7f); p.c->translate(-p.cx, -p.cy); p.pointer(1, -6, p.hi); p.c->restore(); }},
      {"sys.find", [](const P& p) { p.pointer(-2, -4, p.hi); p.ring(1, 1, 11, p.acc, 1.7f); }},
      {"sys.hide", [](const P& p) { p.pointer(-2, -5, p.dim(p.lo)); p.line(-9, 10, 11, -10, p.acc, 1.8f); }},
      {"sys.accelKind", [](const P& p) { p.line(-15, 10, -15, -10, p.lo); p.line(-15, 10, 15, 10, p.lo); p.line(-13, 8, 12, -3, p.lo, 1.4f); p.poly({{-13, 8}, {-2, 5}, {4, -1}, {8, -9}}, p.acc, 1.8f); }},
      {"sys.accelLive", [](const P& p) { p.poly({{-16, 8}, {-6, 5}, {-1, 0}, {3, -9}}, p.acc, 1.8f); p.dot(12, 0, 4, p.rec); }},
      {"sys.layout", [](const P& p) { keyboard(p); }},
      {"song.rebuildSwap", [](const P& p) { p.turn(0, 0, 8.5f, p.acc, 1.8f); p.dot(0, 0, 3, p.hi); }},
      {"look.language", [](const P& p) { p.ring(0, 0, 11, p.hi); p.line(-11, 0, 11, 0, p.lo, 1.1f); p.c->drawOval(SkRect::MakeXYWH(p.cx - 5, p.cy - 11, 10, 22), P::pen(p.acc, 1.4f)); }},
      {"sys.repeatWait", [](const P& p) { keycap(p, -9, 0, 12, p.hi); p.clock(9, 0, 7, p.acc); }},
      {"sys.repeatRate", [](const P& p) { keycap(p, -10, 0, 12, p.hi); for (int i = 0; i < 4; ++i) p.line(1 + i * 4.5f, -5, 1 + i * 4.5f, 5, p.acc, 1.8f); }},
      {"sys.accents", [](const P& p) { keycap(p, 0, 4, 13, p.hi); for (int i = 0; i < 3; ++i) p.dot(-9 + i * 9, -8, 2.6f, i == 1 ? p.acc : p.lo); p.line(1, -12, 3, -10.5f, p.acc, 1.2f); }},
      {"sys.fix", [](const P& p) { keycap(p, -9, 0, 12, p.hi); keycap(p, 8, 0, 12, p.dim(p.lo)); p.cross(8, 0, 4, p.rec); }},
      {"sys.fixMs", [](const P& p) { p.line(-13, -8, -13, 8, p.hi, 2); p.line(-3, -8, -3, 8, p.hi, 2); p.arrow(-8, 0, -4.5f, 0, p.acc, 2.4f); p.arrow(-8, 0, -11.5f, 0, p.acc, 2.4f); p.clock(10, 0, 6.5f, p.lo); }},
      {"sys.doubled", [](const P& p) { keycap(p, -9, 0, 12, p.hi); keycap(p, -5, -3, 12, p.lo); for (int i = 0; i < 3; ++i) p.box(6 + i * 4, 6 - i * 5.f, 2.6f, 3 + i * 5.f, p.acc, 1); }},
      {"sys.forget", [](const P& p) { p.turn(0, 0, 8.5f, p.acc, 1.8f); }},
      {"sys.windowButtons", [](const P& p) { p.frame(-17, -11, 34, 22, p.hi, 2.5f); p.line(-17, -4, 17, -4, p.lo, 1.1f); for (int i = 0; i < 3; ++i) p.dot(-13 + i * 4.5f, -7.5f, 1.5f, p.acc); }},
      {"sys.wifiStart", [](const P& p) { for (float r : {5.f, 10.f, 15.f}) p.arc(0, 8, r, -135, 90, p.acc, 1.9f); p.dot(0, 8, 2, p.hi); }},
      {"sys.fans", [](const P& p) { p.ring(0, 0, 11, p.lo); for (int i = 0; i < 3; ++i) { p.c->save(); p.c->rotate(i * 120.f, p.cx, p.cy); p.c->drawOval(SkRect::MakeXYWH(p.cx - 1, p.cy - 9, 6, 9), P::ink(p.acc)); p.c->restore(); } p.dot(0, 0, 2, p.hi); }},
      {"sys.batteryCare", [](const P& p) { battery(p, -4, 0.78f); p.check(14, 6, 3.6f, p.acc); }},
      {"sys.topBattery", [](const P& p) { p.line(-17, -10, 17, -10, p.lo, 2.4f); p.c->save(); p.c->translate(0, 3); battery(p, 0, 0.6f); p.c->restore(); }},
      {"sys.topClock", [](const P& p) { p.line(-17, -10, 17, -10, p.lo, 2.4f); p.clock(0, 3, 8, p.acc); }},
      {"sys.setMinutes", [](const P& p) { p.ring(0, 2, 9, p.hi, 1.6f); p.line(0, -7, 0, -11, p.hi, 1.8f); p.line(-3, -11, 3, -11, p.hi, 1.8f); p.line(0, 2, 4, -3, p.acc, 1.8f); }},
      {"sys.zone", [](const P& p) { p.ring(0, 0, 10.5f, p.hi); p.line(-10.5f, 0, 10.5f, 0, p.lo, 1.1f); p.c->drawOval(SkRect::MakeXYWH(p.cx - 5, p.cy - 10.5f, 10, 21), P::pen(p.acc, 1.3f)); }},
      {"sys.lock", [](const P& p) { lock(p, 0); }},
      {"sys.lockKind", [](const P& p) { lock(p, -9); for (int i = 0; i < 3; ++i) p.dot(4 + i * 5.5f, 4, 1.8f, p.acc); }},
      {"sys.lockNew", [](const P& p) { lock(p, -7); p.line(11, -5, 11, 5, p.acc, 2); p.line(6, 0, 16, 0, p.acc, 2); }},
      {"sys.lockForget", [](const P& p) { lock(p, 0, true); }},
      {"sys.first", [](const P& p) { screen(p); p.check(0, -2, 5, p.ok); }},
      {"sys.fresh", [](const P& p) { screen(p); p.turn(0, -2.5f, 4.6f, p.acc); }},
  };
  return m;
}

}  // namespace

namespace {
// a switch for each glass window (Look > Glass windows) shares one icon: a pane the song shows through
std::string iconId(const std::string& id) { return id.rfind("glass.", 0) == 0 ? "glass" : id; }
}  // namespace

bool hasRowIcon(const std::string& id) { return icons().count(iconId(id)) != 0; }

void drawRowIcon(SkCanvas* c, const Ctx& x, const std::string& id, const SkRect& r, bool lit) {
  if (const auto it = icons().find(iconId(id)); it != icons().end()) it->second(P(c, x, r, lit));
}

}  // namespace fn::frame
