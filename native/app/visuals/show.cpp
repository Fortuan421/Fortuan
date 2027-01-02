// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "visuals/show.h"

#include <algorithm>
#include <cmath>

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPixmap.h"
#include "include/effects/SkGradientShader.h"

namespace fn::visuals {
namespace {
// the four sounds in the Push's pad colours
constexpr SkColor kInk[4] = {0xffe0a13c, 0xffe0713c, 0xff5b8df0, 0xffa98bff};  // colour: the Push's pads; the audience's screen is the same in every theme

// a soft round light, added to what is there
void light(SkCanvas* c, float x, float y, float r, SkColor color, float a) {
  if (a <= 0 || r <= 0) return;
  const SkColor cs[2] = {color, SK_ColorBLACK};
  SkPaint p;
  // no glow: pictures for the audience, not a light of the app
  p.setShader(SkGradientShader::MakeRadial({x, y}, r, cs, nullptr, 2, SkTileMode::kClamp));
  p.setAlphaf(std::min(1.f, a));
  p.setBlendMode(SkBlendMode::kPlus);
  c->drawRect(SkRect::MakeLTRB(x - r, y - r, x + r, y + r), p);
}

// the video over a place, cut at its sides or at top and bottom, never stretched
void cover(SkCanvas* c, const SkImage* m, const SkRect& to, float zoom, float a, SkBlendMode mode = SkBlendMode::kSrcOver) {
  const float s = std::max(to.width() / m->width(), to.height() / m->height()) * zoom, sw = to.width() / s, sh = to.height() / s;
  SkPaint p;
  p.setAlphaf(a);
  p.setBlendMode(mode);
  c->drawImageRect(m, SkRect::MakeXYWH((m->width() - sw) / 2, (m->height() - sh) / 2, sw, sh), to,
                   SkSamplingOptions(SkFilterMode::kLinear), &p, SkCanvas::kStrict_SrcRectConstraint);
}

// the colour setting: the video keeps its light and dark and takes this hue
constexpr SkColor kTint[6] = {0, 0xffe0a13c, 0xffe8578a, 0xff4c86f0, 0xff9a6bff, 0xff3fc98e};  // colour: the audience's screen is the same in every theme

float falls(double now, double at, double s) {
  const double u = 1 - (now - at) / s;
  return u > 0 && u <= 1 ? (float)u : 0.f;
}
}  // namespace

Sound soundOf(int pitch, bool drum) {
  if (!drum) return Sound::Note;
  // the General MIDI places, which Fortuan's kits follow from 36 up
  if (pitch == 35 || pitch == 36) return Sound::Kick;
  if (pitch >= 37 && pitch <= 40) return Sound::Snare;
  if (pitch == 42 || pitch == 44 || pitch == 46) return Sound::Hat;
  return Sound::Note;
}

Effect Show::effectOf(const std::string& key) const {
  if (layers.effects)
    if (const auto it = layers.effects->find(key); it != layers.effects->end()) return it->second;
  return Effect::Pulse;  // one pulse for every instrument, until one is chosen
}

SkColor Show::inkOf(SkColor own, SkColor track) const {
  if (layers.light == Light::Track && track) return track | 0xff000000;
  if (layers.light == Light::Video && layers.main) {
    SkPixmap pm;
    if (layers.main->peekPixels(&pm)) {
      int r = 0, g = 0, b = 0;
      for (int i = 0; i < 16; ++i) {
        const SkColor k = pm.getColor((i % 4 * 2 + 1) * pm.width() / 8, (i / 4 * 2 + 1) * pm.height() / 8);
        r += SkColorGetR(k), g += SkColorGetG(k), b += SkColorGetB(k);
      }
      // full strength of that hue: light from a dark picture still shows
      if (const int top = std::max({r, g, b}); top > 0) return SkColorSetARGB(255, r * 255 / top, g * 255 / top, b * 255 / top);
    }
  }
  return own;
}

void Show::hit(int pitch, float vel, bool drum, double at, SkColor track) {
  const Sound k = soundOf(pitch, drum);
  const std::string key = soundKey(pitch, drum);
  const float v = std::clamp(vel, 0.f, 1.f);
  if (fNotes.size() >= 32) fNotes.erase(fNotes.begin());
  fNotes.push_back({at, pitch, v, k, key, track});
  fLast = std::max(fLast, at);
  const Effect e = effectOf(key);
  if (e == Effect::Flash && at - fFlash >= kFlashGap) fFlash = at, fFlashVel = v, fFlashTrack = track;
  if (e == Effect::Pulse && at - fPulse >= kFlashGap) fPulse = at, fPulseVel = v, fPulseTrack = track;
  if (e == Effect::Sparks) ++fSparks;
}

int Show::scene(const Moment& m) const { return m.part >= 0 ? m.part : (int)std::floor(std::max(0.0, m.beat) / 32); }

void Show::draw(SkCanvas* c, float w, float h, const Moment& m) {
  c->save();
  c->clipRect(SkRect::MakeWH(w, h));
  c->clear(SK_ColorBLACK);
  const float strength = calm ? .35f : 1.f;
  const float pulse = falls(m.now, fPulse, .45) * fPulseVel * strength;
  float glow = 0, sparks = 0;
  SkColor glowTrack = 0, sparkTrack = 0;
  for (const Note& n : fNotes) {
    const Effect e = effectOf(n.key);
    const float f = falls(m.now, n.at, .45) * n.vel * strength;
    if (e == Effect::Glow && f > glow) glow = f, glowTrack = n.track;
    if (e == Effect::Sparks && f > sparks) sparks = f, sparkTrack = n.track;
  }
  const Layers& v = layers;
  const float light2 = !v.main && !v.hit ? strength : v.lights ? v.intensity : 0.f;  // over video only when asked for
  if (v.main) cover(c, v.main.get(), SkRect::MakeWH(w, h), 1 + .1f * std::max(pulse, glow) * v.intensity, 1);
  if (v.hit) {
    if (v.style == Style::Cut) cover(c, v.hit.get(), SkRect::MakeWH(w, h), 1, 1);
    else if (v.style == Style::Blend) cover(c, v.hit.get(), SkRect::MakeWH(w, h), 1, .35f + .65f * v.intensity, SkBlendMode::kScreen);
    else {
      const float iw = w * (.3f + .25f * v.intensity), ih = iw * h / w;
      cover(c, v.hit.get(), SkRect::MakeXYWH(w - iw - w * .04f, h - ih - w * .04f, iw, ih), 1, 1);
    }
  }
  if (v.colour > 0 && v.colour < 6 && (v.main || v.hit)) {
    SkPaint p;
    p.setColor(kTint[v.colour]);
    p.setAlphaf(.25f + .6f * v.intensity);
    p.setBlendMode(SkBlendMode::kColor);
    c->drawRect(SkRect::MakeWH(w, h), p);
  }
  if (light2 <= 0) {
    c->restore();
    return;
  }
  const float on = light2 / strength;
  if (!v.main && !v.hit)
    light(c, w / 2, h / 2, h * (.5f + .3f * std::max(pulse, glow)), inkOf(kInk[0], fPulseTrack), .18f + .06f * (float)std::sin(m.now * .8));

  // the shared pulse: the whole picture breathes. the chosen ones: light from below, a flash from above, sparks,
  // a light for each note from left to right by pitch
  light(c, w / 2, h / 2, h * (.75f + .25f * pulse), inkOf(kInk[0], fPulseTrack), pulse * on * .9f);
  light(c, w / 2, h * 1.05f, h * .8f, inkOf(kInk[0], glowTrack), glow * on * 1.2f);
  light(c, w / 2, 0, w * .6f, inkOf(kInk[1], fFlashTrack), falls(m.now, fFlash, .3) * fFlashVel * light2 * .95f);
  for (const Note& n : fNotes) {
    if (effectOf(n.key) != Effect::Dots) continue;
    const float x = w * (.08f + .84f * std::clamp((n.pitch - 36) / 48.f, 0.f, 1.f));
    light(c, x, h * (.62f - .3f * n.vel), h * .32f, inkOf(kInk[3], n.track), falls(m.now, n.at, 1.2) * light2);
  }
  if (sparks * on > 0) {
    SkPaint p;
    p.setColor(inkOf(kInk[2], sparkTrack));
    p.setAlphaf(std::min(1.f, sparks * on));
    p.setBlendMode(SkBlendMode::kPlus);
    const float side = std::max(2.f, h / 180);
    for (int i = 0; i < 44; ++i) {
      const float a = (i + fSparks * 7) * 2.4f, r = h * (.1f + .5f * (1 - sparks)) * (.4f + (i * 37 % 10) / 12.f);
      c->drawRect(SkRect::MakeXYWH(w / 2 + std::cos(a) * r * 1.5f, h / 2 + std::sin(a) * r * .8f, side, side), p);
    }
  }
  c->restore();
}

}  // namespace fn::visuals
