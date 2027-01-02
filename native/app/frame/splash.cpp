// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task SPN): see splash.h.
#include "frame/splash.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "arrange/fortuan_logo.h"
#include "core/ui/anim.h"
#include "core/ui/resources.h"
#include "core/safe_text.h"
#include "include/codec/SkCodec.h"
#include "include/codec/SkPngDecoder.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorFilter.h"
#include "include/core/SkData.h"
#include "include/core/SkImage.h"
#include "include/core/SkRRect.h"
#include "include/core/SkTextBlob.h"
#include "include/effects/SkGradientShader.h"

namespace fn::frame {
using namespace ui;

namespace {

std::string gVersionLine = "Axolotl";

// draws utf8 with its glyph box centred on cx (letter spacing ls between characters); anchor 0 = it starts at cx, 1 = it ends there
void drawLine(SkCanvas* c, const SkFont& f, const std::string& s, float cx, float base, float ls, SkColor col, float anchor = 0.5f) {
  size_t n = f.countText(s.data(), s.size(), SkTextEncoding::kUTF8);
  if (!n) return;
  std::vector<SkGlyphID> g(n);
  f.textToGlyphs(s.data(), s.size(), SkTextEncoding::kUTF8, {g.data(), n});
  std::vector<SkScalar> w(n);
  f.getWidths({g.data(), n}, {w.data(), n});
  float total = 0;
  for (size_t i = 0; i < n; ++i) total += w[i] + (i + 1 < n ? ls : 0);
  SkTextBlobBuilder bld;
  const auto& run = bld.allocRunPosH(f, (int)n, 0);
  float x = 0;
  for (size_t i = 0; i < n; ++i) {
    run.glyphs[i] = g[i];
    run.pos[i] = x;
    x += w[i] + ls;
  }
  SkPaint p;
  p.setAntiAlias(true);
  p.setColor(col);
  c->drawTextBlob(bld.make(), cx - total * anchor, base, p);
}

}  // namespace

void setArtVersion(const std::string& version, const std::string& release) {
  gVersionLine = (version.empty() ? std::string() : "v" + version + " · ") + (release.empty() ? std::string("Axolotl") : release);
}
const std::string& artVersionLine() { return gVersionLine; }

namespace {

// the start picture's own colours, the logo's (docs/brand/README.md), so the start looks the same before any theme is read
constexpr SkColor kNight = 0xff06091a;   // colour: the card, the same in every theme
constexpr SkColor kBand = 0xff090d22;    // colour: the band under it
constexpr SkColor kEdge = 0xff2c3574;    // colour: the line between them
// no glow: a colour, for Fortuan OS's start picture
constexpr SkColor kGlow = 0xff4a56c8;    // colour: the light behind the logo
constexpr SkColor kSign = 0xffc3cbff;    // colour: a lit sign
constexpr SkColor kPale = 0xffc3cbf4;    // colour: the version and the status
constexpr SkColor kPill = 0xfff4f6ff;    // colour: the logo's white
constexpr SkColor kGold = 0xfff4c35a;    // colour: the logo's gold
constexpr SkColor kUnlit = 0xff333966;   // colour: the end line before it turns gold

// the two rows of hieroglyphs: real sentences in real groups (tools/native-app/hieroglyphs, docs/brand/hieroglyphs.md).
// signs.png holds both rows at twice the card's points, signs.txt every group's box in it, in the order they are read
struct Signs {
  struct Group { SkRect box; int row; };
  sk_sp<SkImage> picture;
  std::vector<Group> groups;
  Signs() {
    const res::Blob *p = res::find("art/splash-signs.png"), *t = res::find("art/splash-signs.txt");
    if (!p || !t) return;
    SkCodec::Result r;
    auto codec = SkPngDecoder::Decode(SkData::MakeWithoutCopy(p->data, p->size), &r);
    if (codec) picture = std::get<0>(codec->getImage());
    const std::string text((const char*)t->data, t->size);
    int x, y, w, h, row, used = 0;
    for (const char* at = text.c_str(); std::sscanf(at, "%d %d %d %d %d%n", &x, &y, &w, &h, &row, &used) == 5; at += used)
      groups.push_back({SkRect::MakeXYWH((float)x, (float)y, (float)w, (float)h), row});
  }
};

// the start-up splash: the whole window, the splash card in the middle
class SplashView : public View {
 public:
  SplashView(std::function<bool()> step, std::function<void()> done) : fStep(std::move(step)), fDone(std::move(done)) { movable = false; wholeWindow = true; }
  void paint(SkCanvas* c, const Ctx& x) override {
    SkSize ws = window() ? window()->size() : SkSize{0, 0};
    if (ws.width() > 0 && (std::fabs(ws.width() - bounds().width()) > 0.5f || std::fabs(ws.height() - bounds().height()) > 0.5f)) {
      width(ws.width()).height(ws.height());  // follows the window
      relayout();
    }
    if (fPhase == Shown && !fWaiting) {  // first frame on screen: the loading starts on the next one
      fWaiting = true;
      wakeAt(x.now + 0.03);
    }
    const SkRect b = bounds();
    const float k = fPhase >= Going ? fOut.at(x.now) : 0.f;
    SkPaint bg;
    bg.setColor(SkColorSetARGB((U8CPU)std::lround(255 * (1 - k)), 2, 3, 8));
    c->drawRect(b, bg);
    const float cw = std::round(std::max(40.f, std::min({kCardW, b.width() * 0.8f, b.height() * 0.82f * kCardW / kCardH})));
    const float ch = std::round(cw * kCardH / kCardW);
    const SkRect card = SkRect::MakeXYWH(std::round(b.centerX() - cw / 2), std::round(b.centerY() - ch / 2), cw, ch);
    c->save();
    if (k > 0) {  // dive into the logo: grows to 1.22x while it fades
      const float s = 1 + 0.22f * k, cy = card.top() + kLogoMid * cw / kCardW;
      c->translate(card.centerX(), cy);
      c->scale(s, s);
      c->translate(-card.centerX(), -cy);
      c->saveLayerAlphaf(nullptr, 1 - k);
    }
    c->clipRRect(SkRRect::MakeRectXY(card, 12, 12), true);
    drawCard(c, card, x, fPhase >= Staying ? "Ready" : "Starting Fortuan…");
    if (k > 0) c->restore();
    c->restore();
  }
  void wake(double now) override {
    if (fPhase == Shown) {
      fPhase = Loading;
      fLast = window() ? window()->now() : now;
      animate();  // every frame: one step of the loading, and the light moves
    } else if (fPhase == Staying) {
      startOut(now);
    }
  }
  bool tick(double now) override {
    // a frame that came late (a step that took long) does not make the light jump
    const double dt = std::clamp(now - fLast, 0.0, 0.05);
    fLast = now;
    moveLight(dt, now);
    invalidate();
    if (fPhase == Loading) {
      if (!fStep || fStep()) {  // loaded: it stays a second
        fPhase = Staying;
        fLoaded = window() ? window()->now() : now;
        fAwakeThen = fAwake;
        wakeAt(fLoaded + kHold);
      }
      return true;
    }
    if (fPhase == Staying) return true;
    if (fPhase != Going) return false;
    if (fOut.running(now)) return true;
    fPhase = Gone;
    auto done = std::move(fDone);
    if (window()) window()->closeLayer(this);
    if (done) done();
    return false;
  }
  bool pointer(const PointerEvent& e, SkPoint) override {
    if (e.kind == PointerEvent::Down && fPhase == Staying) startOut(now());
    return true;
  }
  bool key(const KeyEvent& e) override {
    if (fPhase == Staying) startOut(now());
    return true;
  }
  bool ownsSpace() const override { return true; }  // any key ends it
  std::string describe() const override { return "Splash"; }

 private:
  enum Phase { Shown, Loading, Staying, Going, Gone };
  static constexpr float kCardW = 720, kCardH = 440;  // at most (Ilja, 28 Dec 2026: a little larger than Cubase's and Bitwig's)
  static constexpr float kLogoMid = 194, kFoot = 388;  // the logo's middle and the line above the band, from the card's top
  static constexpr double kHold = 1.0;    // it stays this long once everything is loaded (Ilja, 23 Dec 2026)
  static constexpr double kWaking = 2.6;  // seconds the wave takes to draw itself while the loading runs
  static constexpr double kHurry = 0.75;  // loaded sooner: it is complete this long after, so the whole logo is always seen

  // Fortuan OS's start picture (Ilja, 28 Dec 2026: "the one with the blue glow"): the wave draws itself inside the logo, the
  // groups light up in the order they are read, the gold line comes last, then the blue light breathes slowly
  void moveLight(double dt, double now) {
    if (Tween::instant) {
      fAwake = 1;
      return;
    }
    fTime += dt;
    if (fPhase == Loading) fAwake = std::min(1.0, fAwake + dt / kWaking);
    else if (fPhase >= Staying) fAwake = fAwakeThen + (1 - fAwakeThen) * std::clamp((now - fLoaded) / kHurry, 0.0, 1.0);
  }
  // night blue, the light behind the logo, a row of signs above and one below it, and a band with the name, the version
  // and what is going on. Measures in points of the 720 wide card.
  void drawCard(SkCanvas* c, const SkRect& card, const Ctx& x, const char* status) {
    const float u = card.width() / kCardW, L = card.left(), T = card.top(), R = card.right();
    const float a = (float)fAwake, foot = std::round(T + kFoot * u);
    const SkPoint mid = {card.centerX(), T + kLogoMid * u};
    SkPaint p;
    p.setColor(kNight);
    c->drawRect(card, p);
    const float breath = Tween::instant ? 0.f : 0.05f * (float)std::sin(fTime * 1.8);
    const float glow = (0.35f + 0.65f * a) * (1 + breath);
    const SkColor light[3] = {SkColorSetA(kGlow, (U8CPU)std::lround(std::min(1.f, 0.62f * glow) * 255)), SkColorSetA(kGlow, (U8CPU)std::lround(0.2f * glow * 255)), SkColorSetA(kGlow, 0)};
    const SkScalar stops[3] = {0, 0.45f, 1};
    SkPaint lit;
    lit.setDither(true);
    // no glow: Fortuan OS's start picture, Ilja's pick of 28 Dec 2026
    lit.setShader(SkGradientShader::MakeRadial(mid, 330 * u, light, stops, 3, SkTileMode::kClamp));
    c->drawRect(SkRect::MakeLTRB(L, T, R, foot), lit);

    const Signs& s = fSigns;
    if (s.picture) {
      const float k = card.width() / (float)s.picture->width(), half = (float)s.picture->height() / 2;
      const float n = (float)s.groups.size();
      const SkSamplingOptions how(SkFilterMode::kLinear, SkMipmapMode::kLinear);
      SkPaint sign;
      sign.setColorFilter(SkColorFilters::Blend(kSign, SkBlendMode::kSrcIn));
      for (size_t i = 0; i < s.groups.size(); ++i) {
        const auto& g = s.groups[i];
        const float on = std::clamp(a * (n + 1) - (float)i, 0.f, 1.f);
        sign.setAlphaf(0.13f + 0.72f * on);
        const float top = T + (g.row ? 290.f : 38.f) * u;
        c->drawImageRect(s.picture, g.box, SkRect::MakeXYWH(L + g.box.left() * k, top + (g.box.top() - (float)g.row * half) * k, g.box.width() * k, g.box.height() * k), how, &sign,
                         SkCanvas::kStrict_SrcRectConstraint);
      }
    }

    LogoLook logo;
    logo.pill = kPill;
    logo.cut = kNight;
    const float gold = std::clamp((a - 0.86f) / 0.14f, 0.f, 1.f);
    logo.bar = mix(kGold, kUnlit, gold);
    logo.drawn = a;
    logo.unit = 0.29f * u;
    drawFortuanLogo(c, SkRect::MakeXYWH(mid.x() - 130 * u, mid.y() - 70 * u, 260 * u, 140 * u), logo);

    p.setColor(kBand);
    c->drawRect(SkRect::MakeLTRB(L, foot, R, card.bottom()), p);
    p.setColor(kEdge);
    c->drawRect(SkRect::MakeXYWH(L, foot, card.width(), 1), p);
    const float base = foot + 33 * u;
    const SkFont name = x.text.inter(700, 22 * u);
    drawLine(c, name, "Fortuan", L + 24 * u, base, -0.3f * u, SK_ColorWHITE, 0);
    const float nw = name.measureText("Fortuan", 7, SkTextEncoding::kUTF8);
    drawLine(c, x.text.inter(400, std::max(11.f, 11.5f * u)), gVersionLine, L + 24 * u + nw + 11 * u, base, 0.45f * u, SkColorSetA(kPale, 225), 0);
    drawLine(c, x.text.inter(400, std::max(11.f, 10.f * u)), status, R - 24 * u, base, 0.15f * u, SkColorSetA(kPale, 185), 1);
  }
  void startOut(double now) {
    if (fPhase != Staying) return;
    fPhase = Going;
    fOut.start(0, 1, now, 0.8);
    invalidate();
    animate();
  }
  std::function<bool()> fStep;
  std::function<void()> fDone;
  Signs fSigns;
  Tween fOut;
  Phase fPhase = Shown;
  bool fWaiting = false;
  double fLast = 0;                       // frame clock of the last tick
  double fTime = 0;                       // seconds of light so far
  double fAwake = 0;                      // how much of the wave is drawn: 0 none, 1 all of it
  double fAwakeThen = 0, fLoaded = 0;     // how far it was when the loading was done, and when that was
};

}  // namespace

View* openSplash(Window& w, std::function<bool()> step, std::function<void()> done) {
  auto v = std::make_unique<SplashView>(std::move(step), std::move(done));
  SkSize s = w.size();
  v->width(std::max(1.f, s.width())).height(std::max(1.f, s.height()));
  return w.openLayer(std::move(v), {0, 0}, true);
}

}  // namespace fn::frame
