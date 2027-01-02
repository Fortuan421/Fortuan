// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: feedback from inside the app (Ilja, 27 Dec 2026: "so the user needs to do the least amount of work and the
// least amount of clicks"). The button beside ? opens a small window that is ready to be written in; Cmd/Ctrl + Enter sends.
// It talks to the same small server as the feedback page (feedback/ in the repository), so all answers are read together.
// Nothing goes out before Send is pressed, not even a look for new questions: those come back with the thank-you.
// Commands: help.feedback, help.report (the same window), assistant.report (about an answer of the assistant).
#pragma once
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "frame/json.h"

namespace fn {
class AppCore;
}

namespace fn { struct PointerEvent; struct KeyEvent; struct ScrollEvent; struct FrameTiming; }

namespace fn::feedback {

extern std::string server;  // "https://..." without a slash at the end; tests put their own here

struct Area { std::string id, name, ask; };
struct Statement { std::string id, text; bool off = false; };
struct Votes { double y = 0, n = 0; };
struct Page {
  std::vector<Area> areas;
  std::vector<Statement> statements;
  std::map<std::string, Votes> tally;
};
bool readPage(const std::string& json, Page& out);  // false = not a page, `out` stays as it was
Page builtInPage();                                 // feedback/public/questions.json as it was when this version was made
// Which statement to ask next: as public/choose.js does, the less is known about one the likelier it comes, and settled ones
// (40 votes and clearly to one side) not at all. `dice` gives 0..1. Null = none is left.
const Statement* choose(const Page& p, const std::vector<std::string>& answered, double (*dice)());

struct Answer {
  std::string text, area, contact, ver, os, src = "app";
  std::string vote, says;  // a statement's id and y, n or m
};
frame::Json bodyOf(const Answer& a);  // only what is filled in

void install(AppCore& app);
// A search of the ? menu that found no tutorial (lessons/find.h safeWords): the words and the version, nothing else.
// found: something else was found (a command), or nothing at all. done(true) = it arrived.
void sendSearch(AppCore& app, const std::string& words, bool found, std::function<void(bool)> done = {});
// ---- use.cpp: the use log (crash/use_log.h), written only while Settings > Developer > "Record what I do" is on
void installUse(AppCore& app);
void useSwitched(AppCore& app);      // the setting changed: it starts or ends at once
std::string useFolder(AppCore& app);
void usePointer(AppCore& app, const PointerEvent& e);  // before the window gets it: a press may take away what it was on
void useKey(AppCore& app, const KeyEvent& e);
void useScroll(AppCore& app, const ScrollEvent& e);
void useFrame(AppCore& app, const FrameTiming& t);     // after every drawn picture

void installCrash(AppCore& app);  // the question after a crash, and its report (crash_window.cpp)


// ---- trouble.cpp: sound gaps and slow pictures, reported if the person wants it, and "the crash you reported is fixed"
// to the server; `said` = the notice when it arrived, "" = none. keep = it waits in a file for the next start if it does not
// arrive. done gets the server's status.
void send(AppCore& app, const std::string& body, const std::string& said, std::function<void(int status)> done = {}, bool keep = true);
// Sound gaps and slow pictures are only collected. With "Send performance reports automatically" on they go together, at
// most every 3 days and never within an hour of the last trouble; else "Send now" in the Performance test window sends them.
std::string foundLine(AppCore& app);  // "2 collected", "Nothing collected"
std::string foundText(AppCore& app);  // all that would be sent, "" = nothing
void sendFound(AppCore& app, bool byHand);
extern std::function<double()> wallClock;  // seconds since 1970; tests put their own here
void installTrouble(AppCore& app);
void troubleFrame(AppCore& app, double cpuMs);  // after every drawn picture; costs two additions
void sayFixed(AppCore& app);                    // once: a crash this computer reported has its repair in this version
std::vector<std::string> fixedFor(const std::string& list, std::vector<std::string>& sent);  // the lines of `list` for `sent`, which are taken out of it

}  // namespace fn::feedback
