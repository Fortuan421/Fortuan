// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// The pointer's pictures (core/pointers.h).
#include "core/pointers.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkGradientShader.h"
#include "include/utils/SkParsePath.h"

namespace fn {
namespace {
struct Line { const char* path = nullptr; float width = 0; };
struct Pic {
  const char* name;
  float hotX, hotY;
  const char* fill;
  Line line[2];
  Line in;
  bool round = true;
  float grow = 0;
  int colour = 0, edge = 1;
  SkColor own = SK_ColorWHITE;
};
#include "core/pointer_shapes.inc"

const struct { const char* name; SkColor c; } kColours[] = {{"Black", 0xff0b0b0c}, {"White", 0xffffffff}, {"Yellow", 0xffffe100}, {"Orange", 0xffff8a1f},  // colour: the pointer's, chosen in Settings
                                                            {"Pink", 0xffff4fa3}, {"Green", 0xff3fe07a}, {"Blue", 0xff2f7bff}};  // colour: the pointer's
constexpr SkColor kDark = 0xff0b0b0c;  // colour: the pointer's edge, seen on any ground
constexpr float kUnit = 0.8f;  // points of one step of the grid: a picture is 26 points high

PointerLook gLook;

SkColor edgeOf(SkColor c) { return c == kDark || c == 0xff2f7bff ? SK_ColorWHITE : kDark; }  // colour: Blue has a white edge

const Pic* named(const Pic* a, size_t n, const char* name) {
  for (size_t i = 0; i < n; ++i) if (!std::strcmp(a[i].name, name)) return a + i;
  return nullptr;
}
const Pic* role(const char* n) { return named(kRoles, std::size(kRoles), n); }
const Pic* toolOf(Cursor c) {
  const char* n = nullptr;
  switch (c) {
    case Cursor::Pen: n = "pen"; break;
    case Cursor::Curve: n = "fade"; break;
    case Cursor::Scissors: n = "cut"; break;
    case Cursor::Eraser: n = "erase"; break;
    case Cursor::Mute: n = "mute"; break;
    case Cursor::Glue: n = "glue"; break;
    case Cursor::Listen: n = "listen"; break;
    case Cursor::Zoom: n = "zoom"; break;
    case Cursor::Marquee: n = "box"; break;
    default: return nullptr;
  }
  return named(kTools, std::size(kTools), n);
}

// one picture with its exact point at 0,0, `k` points a step of the grid
struct Draw { const Pic* p; float x = 0, y = 0, k = kUnit; SkColor c = SK_ColorWHITE; int edge = 1; bool byCorner = false; };

void draw(SkCanvas* to, const Draw& d) {
  static const float kEdge[] = {0, 1.5f, 2.7f, 1.9f};
  const Pic& p = *d.p;
  const SkColor edge = edgeOf(d.c), outer = edge == SK_ColorWHITE ? kDark : SK_ColorWHITE;
  const float w = kEdge[std::clamp(d.edge, 1, 3)];
  to->save();
  to->translate(d.x, d.y);
  to->scale(d.k, d.k);
  if (!d.byCorner) to->translate(-p.hotX, -p.hotY);
  SkPaint a;
  a.setAntiAlias(true);
  a.setStrokeJoin(p.round ? SkPaint::kRound_Join : SkPaint::kMiter_Join);
  a.setStrokeCap(p.round ? SkPaint::kRound_Cap : SkPaint::kButt_Cap);
  a.setStrokeMiter(3);
  auto path = [&](const char* svg, float width, bool fill, SkColor c) {
    const auto s = svg && *svg ? SkParsePath::FromSVGString(svg) : std::nullopt;
    if (!s) return;
    a.setColor(c);
    a.setStyle(!fill ? SkPaint::kStroke_Style : width > 0 ? SkPaint::kStrokeAndFill_Style : SkPaint::kFill_Style);
    a.setStrokeWidth(width);
    to->drawPath(*s, a);
  };
  auto layer = [&](SkColor c, float more) {
    path(p.fill, p.grow + more * 2, true, c);
    for (const Line& l : p.line) path(l.path, l.width + more * 2, false, c);
  };
  if (d.edge == 3) layer(outer, w + 1.7f);
  layer(edge, w);
  layer(d.c, 0);
  a.setStrokeCap(SkPaint::kRound_Cap);
  path(p.in.path, p.in.width, false, edge);
  to->restore();
}

// what surrounds the pointer: a ring in two colours so it is seen on any ground (who had the soft light gets it too)
void around(SkCanvas* to, SkColor body, float most) {
  const SkPoint at{5, 6};
  SkPaint a;
  a.setAntiAlias(true);
  const float r = std::min(25.f, most - 3);
  a.setStyle(SkPaint::kStroke_Style);
  a.setColor(SkColorSetA(kDark, 200));
  a.setStrokeWidth(4.5f);
  to->drawCircle(at, r, a);
  a.setColor(body == kDark ? SK_ColorWHITE : body);
  a.setStrokeWidth(2.2f);
  to->drawCircle(at, r, a);
}
}  // namespace

ToolAids& toolAids() { static ToolAids a; return a; }
const PointerLook& pointerLook() { return gLook; }
bool setPointerLook(const PointerLook& l) {
  if (l == gLook) return false;
  gLook = l;
  return true;
}
std::vector<std::string> pointerLooks() {
  std::vector<std::string> v;
  for (const Pic& p : kLooks) v.push_back(p.name);
  return v;
}
std::vector<std::string> pointerColours() {
  std::vector<std::string> v;
  for (const auto& c : kColours) v.push_back(c.name);
  return v;
}
bool toolCursor(Cursor c) { return toolOf(c) != nullptr; }

bool cursorPicture(Cursor c, float scale, std::vector<uint32_t>& rgba, int& side, float& hotX, float& hotY) {
  return pointerPicture(gLook, c, scale, rgba, side, hotX, hotY);
}

bool pointerPicture(const PointerLook& l, Cursor c, float scale, std::vector<uint32_t>& rgba, int& side, float& hotX, float& hotY) {
  const Pic* tool = toolOf(c);
  if (tool && l.tool == PointerLook::Off) tool = nullptr, c = Cursor::Arrow;
  const bool ours = l.look > 0;
  if (!tool && !ours && c != Cursor::Stretch) return false;
  // the arrow: the look's, else the one that is closest to the system's own
#ifdef __APPLE__
  constexpr int kUsual = 2;
#else
  constexpr int kUsual = 3;
#endif
  const Pic& look = kLooks[std::clamp(ours ? l.look : kUsual, 1, (int)std::size(kLooks)) - 1];
  const SkColor body = kColours[std::clamp(ours && l.colour ? l.colour : look.colour, 1, (int)std::size(kColours)) - 1].c;
  const int edge = ours && l.edge ? l.edge : look.edge;
  std::vector<Draw> v;
  float k = 1;
  if (tool) {
    k = std::clamp(l.toolSize, 1.f, 3.f);
    const SkColor tint = l.toolColour == 1 ? SK_ColorWHITE : l.toolColour == 2 ? kDark : l.toolColour == 3 ? body : tool->own;
    if (l.tool == PointerLook::Itself) v.push_back({tool, 0, 0, kUnit, tint});
    else if (l.tool == PointerLook::WithArrow) v = {{&look, 0, 0, kUnit, body, edge}, {tool, 14, 14, 0.52f, tint, 1, true}};
    else v = {{&kLooks[6], 0, 0, kUnit, tint == kDark ? kDark : SK_ColorWHITE}, {tool, 8, 8, 0.52f, tint, 1, true}};
  } else {
    const Pic* p = &look;
    switch (c) {
      case Cursor::Point: p = role("point"); break;
      case Cursor::Text: p = role("text"); break;
      case Cursor::SizeH: p = role("sizeH"); break;
      case Cursor::SizeV: p = role("sizeV"); break;
      case Cursor::Grab: p = role("grab"); break;
      case Cursor::Grabbing: p = role("grabbing"); break;
      case Cursor::Move: p = role("move"); break;
      case Cursor::No: p = role("no"); break;
      case Cursor::Stretch: p = role("stretch"); break;
      case Cursor::Cross: p = &kLooks[6]; break;
      default: break;
    }
    v.push_back({p, 0, 0, kUnit, ours ? body : SK_ColorWHITE, ours ? edge : 1});
    if (c == Cursor::Copy) v.push_back({role("plus"), 14, 14, 0.52f, 0xff3fe07a, 1, true});  // colour: a copy's plus is green on every system
  }
  // the room it needs around its exact point, in points
  SkRect box = SkRect::MakeEmpty();
  for (const Draw& d : v) {
    const float x = d.byCorner ? d.x : d.x - d.p->hotX * d.k, y = d.byCorner ? d.y : d.y - d.p->hotY * d.k;
    const float rim = (d.edge == 3 && !d.p->round ? 9 : 4) * d.k;  // a sharp corner's edge reaches far
    box.join(SkRect::MakeXYWH(x, y, 32 * d.k, 32 * d.k).makeOutset(rim, rim));
  }
  scale = std::max(0.25f, scale) * k;
  constexpr float kMostPx = 256;  // more is no hardware pointer on any computer
  const float most = ours && l.see ? std::min(38.f, kMostPx / scale / 2 - 7) : 0;
  if (most > 12) box.join(SkRect::MakeXYWH(5 - most, 6 - most, most * 2, most * 2).makeOutset(2, 2));
  side = std::max(8, (int)std::ceil(std::max(box.width(), box.height()) * scale));
  rgba.assign((size_t)side * side, 0);
  auto surf = SkSurfaces::WrapPixels(SkImageInfo::Make(side, side, kRGBA_8888_SkColorType, kPremul_SkAlphaType), rgba.data(), (size_t)side * 4);
  if (!surf) return false;
  SkCanvas* to = surf->getCanvas();
  // the exact point on a whole pixel, or a line through it is a grey one
  const float px = std::round(-box.left() * scale), py = std::round(-box.top() * scale);
  to->translate(px, py);
  to->scale(scale, scale);
  if (most > 12) around(to, body, most);
  for (const Draw& d : v) draw(to, d);
  hotX = px / scale * k;
  hotY = py / scale * k;
  return true;
}

}  // namespace fn
