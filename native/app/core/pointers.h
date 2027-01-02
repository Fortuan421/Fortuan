// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// The pointer's pictures: the tools' own ones on every system, and on Fortuan OS the whole pointer (Ilja, 27 Dec 2026). The choices
// are Settings > Look > Pointer and Settings > System > Pointer look; docs/native-ui/pointers.md. UI thread only.
#pragma once
#include <string>
#include <vector>

#include "include/core/SkPoint.h"
#include "platform/platform.h"

namespace fn {

struct PointerLook {
  enum Tool : uint8_t { Itself, WithArrow, WithCross, Off };
  Tool tool = Itself;      // what a tool looks like; Off = the plain arrow
  float toolSize = 1;
  int toolColour = 0;      // 0 each tool's own, 1 white, 2 black, 3 as the pointer
  // Fortuan OS: every shape is ours
  int look = 0;            // 0 = the system's shapes, else a place in pointerLooks(), from 1
  int colour = 0;          // 0 = the look's own, else a place in pointerColours(), from 1
  int edge = 0;            // 0 = the look's own, 1 thin, 2 thick, 3 double
  int see = 0;             // above 0 = a ring around it (1 was a soft light until 2 Jan 2027)
  bool operator==(const PointerLook&) const = default;
};
const PointerLook& pointerLook();
bool setPointerLook(const PointerLook& l);  // true = it changed: tell the host (Host::pointersChanged)

// what helps while a tool is in the hand (Settings > Look > Pointer)
struct ToolAids {
  int guide = 2;           // a line where it will land: 0 off, 1 its time, 2 its time and its height
  int text = 2;            // beside the pointer: 0 nothing, 1 the place ("6.2"), 2 the place and what a click does ("6.2 Cut")
  bool arrowAgain = false; // after one use the arrow comes back; Shift keeps the tool
};
ToolAids& toolAids();

// The line and the words of a tool over a screen that is moved over: drawn in that screen's overlay, nothing under it is
// painted again
struct ToolAim {
  float x = -1, y = -1;    // the upright line, the level one; -1 = none
  SkPoint at{0, 0};        // the pointer
  std::string say;
  bool operator==(const ToolAim&) const = default;
  bool empty() const { return x < 0 && y < 0 && say.empty(); }
};

std::vector<std::string> pointerLooks();    // "Fortuan", "Round", ...
std::vector<std::string> pointerColours();  // "Black", "White", ...
bool toolCursor(Cursor c);                  // one of the tools' pictures

// cursorPicture (platform/platform.h) with a look of one's own: the picture in Settings, the pointers of other programs
bool pointerPicture(const PointerLook& l, Cursor c, float scale, std::vector<uint32_t>& rgba, int& side, float& hotX, float& hotY);

}  // namespace fn
