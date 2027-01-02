// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// "Your playing" (engine/core/hands.h): what it hears of notes and of sound, how soon it learns, what it costs, and that the
// same notes give the same movement at any buffer size.   build/alhandscheck
#include <chrono>
#include <cstdio>
#include <string>
#include "../engine/core/mod_graph.h"
#include "../engine/core/mod_watch.h"
using namespace al;
static int fails = 0, total = 0;
static void check(const std::string& n, bool ok, double v) { total++; if (!ok) fails++; printf("%s %-90s %.6g\n", ok ? "ok  " : "FAIL", n.c_str(), v); }
// notes at `every` ms, `len` ms long, as hard as vel, for `ms`; a quantum of q samples
static hands::Ear played(double every, double len, double vel, double pitch, double ms, int q = 128) {
    hands::Ear e; const double dt = 1000.0 * q / 48000; double next = 0;
    for (double t = 0; t < ms; t += dt) { if (t + dt > next) { e.note(vel, pitch); next += every; } e.step(std::fmod(t, every) < len, 0, 90, dt); }
    return e;
}
int main() {
    const auto calm = played(1000, 900, .3, 45, 6000), wild = played(110, 60, .95, 80, 6000), mid = played(400, 200, .6, 60, 6000);
    check("many hard notes are livelier than a few soft ones", hands::lively(wild.f) > hands::lively(calm.f) + .35, hands::lively(wild.f) - hands::lively(calm.f));
    check("held notes and short ones differ", calm.f[hands::LONG] > wild.f[hands::LONG] + .2, calm.f[hands::LONG] - wild.f[hands::LONG]);
    check("high and low differ", wild.f[hands::HIGH] > calm.f[hands::HIGH] + .3, wild.f[hands::HIGH]);
    std::vector<hands::Moment> L; auto teach = [&](const hands::Ear& e, double v) { hands::Moment m; for (int i = 0; i < hands::N; i++) m.f[i] = e.f[i]; m.v = v; hands::learn(L, m); };
    check("nothing learned: playing moves it by its depth", std::fabs(hands::read(L, wild.f, .5, .4) - .4 * hands::lively(wild.f)) < 1e-12, hands::read(L, wild.f, .5, .4));
    teach(calm, .2);
    check("one moment is enough: the knob stands where the hand put it", std::fabs(.5 + hands::read(L, calm.f, .5, .4) - .2) < .015, .5 + hands::read(L, calm.f, .5, .4));
    teach(wild, .9);
    check("the second way of playing has its own place", std::fabs(.5 + hands::read(L, wild.f, .5, .4) - .9) < .015, .5 + hands::read(L, wild.f, .5, .4));
    check("and the first keeps its own", std::fabs(.5 + hands::read(L, calm.f, .5, .4) - .2) < .015, .5 + hands::read(L, calm.f, .5, .4));
    const auto again = played(105, 62, .92, 79, 5000); check("played about the same way: about the same place", std::fabs(.5 + hands::read(L, again.f, .5, .4) - .9) < .04, .5 + hands::read(L, again.f, .5, .4));
    { double f[hands::N]; for (int k = 0; k < hands::N; k++) f[k] = (calm.f[k] + wild.f[k]) / 2; check("half way between two far ones it stands in between", std::fabs(.5 + hands::read(L, f, .5, .4) - .55) < .05, .5 + hands::read(L, f, .5, .4)); }
    teach(wild, .6); check("taught again: the new place counts, not the middle of both", L.size() == 2 && std::fabs(.5 + hands::read(L, wild.f, .5, .4) - .6) < .03, .5 + hands::read(L, wild.f, .5, .4));
    { double a = hands::read(L, calm.f, .5, .4), most = 0; for (int i = 1; i <= 1000; i++) { double f[hands::N]; for (int k = 0; k < hands::N; k++) f[k] = calm.f[k] + (wild.f[k] - calm.f[k]) * i / 1000; const double v = hands::read(L, f, .5, .4); most = std::max(most, std::fabs(v - a)); a = v; } check("from one way of playing to the other it never jumps (largest of 1000 steps)", most < .01, most); }
    { hands::Ear e = mid; const double was = .5 + hands::read(L, e.f, .5, .4); double first = -1; for (int i = 0; i < 4000 && first < 0; i++) { if (i % 40 == 0) e.note(1, 80); e.step(true, 0, 90, 128 / 48.0); if (std::fabs(.5 + hands::read(L, e.f, .5, .4) - was) > .01) first = (i + 1) * 128 / 48.0; } check("playing differently is heard within 50 ms (ms)", first > 0 && first < 50, first); }
    for (int i = 0; i < 300; i++) { hands::Moment m; for (int k = 0; k < hands::N; k++) m.f[k] = std::fmod((i + 1) * (k + 1) * .6180339, 1.0); m.v = std::fmod(i * .377, 1.0); hands::learn(L, m); } check("a full memory stays full, no larger", L.size() == (size_t)hands::MOST, (double)L.size());
    { bool ok = true; for (double x : {-1e9, 1e9, (double)NAN, (double)INFINITY}) { hands::Ear e; e.note(x, x); e.sound(x, 1000, 2.67); e.step(true, x, 90, 2.67); const double v = hands::read(L, e.f, .5, 1); ok = ok && std::isfinite(v) && std::fabs(v) <= 1; } check("absurd numbers do nothing absurd", ok, 0); }
    { const auto a = played(400, 200, .6, 60, 6000, 32), b = played(400, 200, .6, 60, 6000, 512); double d = 0; for (int i = 0; i < hands::N; i++) d = std::max(d, std::fabs(a.f[i] - b.f[i])); check("32 or 512 samples a block: the same within 3 %", d < .03, d); }
    {   // a voice, no notes: bursts of a tone
        auto sung = [](double amp, double hz, double every) { hands::Ear e; const double dt = 128 / 48.0; for (double t = 0; t < 5000; t += dt) { const bool on = std::fmod(t, every) < every * .6; e.sound(on ? amp * amp / 2 : 0, on ? 2 * hz : 0, dt); e.step(e.on, 0, 90, dt); } return e; };
        const auto soft = sung(.01, 150, 1200), loud = sung(.6, 500, 250); check("a voice: louder, faster and higher is heard as that", hands::lively(loud.f) > hands::lively(soft.f) + .2 && loud.f[hands::HIGH] > soft.f[hands::HIGH] + .05, hands::lively(loud.f) - hands::lively(soft.f));
        hands::Ear e; for (int i = 0; i < 4000; i++) { e.sound(0, 0, 2.67); e.step(e.on, 0, 90, 2.67); } check("silence is no playing", hands::lively(e.f) == 0 && e.rest > 1e4, hands::lively(e.f)); }
    {   // somebody who plays everything softly: three ways of playing, .12 apart, each keep their own place
        std::vector<hands::Moment> S; auto at = [](double x) { hands::Moment m; for (int k = 0; k < hands::N; k++) m.f[k] = .4; m.f[hands::HARD] = x; return m; };
        for (int i = 0; i < 3; i++) { auto m = at(.2 + .12 * i); m.v = i == 1 ? .9 : .1; hands::learn(S, m); } double worst = 0;
        for (int i = 0; i < 3; i++) worst = std::max(worst, std::fabs(.5 + hands::read(S, at(.2 + .12 * i).f, .5, .4) - (i == 1 ? .9 : .1)));
        check("small differences of a soft player keep their own places", S.size() == 3 && worst < .2, worst);
        double a = hands::read(S, at(0).f, .5, .4), most = 0; for (int i = 1; i <= 1000; i++) { const double v = hands::read(S, at(i * .001).f, .5, .4); most = std::max(most, std::fabs(v - a)); a = v; }
        check("and between them the knob glides", most < .02, most); }
    {   // through the graph: text in, value out; its state goes on into the next one
        JValue q; std::string err; std::string ex; for (int k = 0; k < hands::N; k++) ex += std::to_string(wild.f[k]) + ","; ex += "0.9";
        parseJson("{\"t\":\"hands\",\"rl\":90,\"mo\":0.5,\"od\":0.4,\"d\":1,\"amt\":1,\"ex\":[" + ex + "]}", q, err);
        auto place = [](const JValue&, ModGraph::Src& M) { M.node = 0; return true; }; ModGraph A, B; const int i = A.addSource(q, place, 120), j = B.addSource(q, place, 120);
        ModGraph::Lane la; la.node = 0; la.routes.push_back({i, 1}); A.lanes.push_back(la); B.lanes.push_back(la); A.nameSource(i, "x"); B.nameSource(j, "x"); A.seal(); B.seal(); *A.src[(size_t)i].ear = wild;
        ModGraph::Now t; check("the engine reads what the song kept", std::fabs(.5 + A.valueOf(i, t) - .9) < .02, .5 + A.valueOf(i, t)); B.carryFrom(A); check("an edit while playing does not jump", A.valueOf(i, t) == B.valueOf(j, t), B.valueOf(j, t)); }
    { double s = 0; hands::Ear e = mid; const int n = 200000; const auto t0 = std::chrono::steady_clock::now(); for (int i = 0; i < n; i++) { e.step(true, .2, 90, 2.67); s += hands::read(L, e.f, .5, .4); } const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / n; printf("info %d moments: %.2f microseconds a block (%g)\n", (int)L.size(), us, s); check("a full memory costs less than 20 microseconds a block", us < 20, us); }
    {   // the pads let a knob go again, and leave for the take what they did
        hands::Ear e; const double dt = 128 / 48.0; e.note(1, 80); double up = 0; for (int i = 0; i < 15; i++) { e.step(false, 0, 90, dt); e.stir(dt); up = e.awake; } check("the pads have the knob 40 ms after a hit", up > .98, up);
        for (int i = 0; i < 1800; i++) { e.step(false, 0, 90, dt); e.stir(dt); } check("and let it go when nobody plays any more", e.awake == 0, e.awake);
        ModTape t; uint64_t at = 0; ModTape::Move m; std::vector<ModTape::Move> got; auto v = [](double b) { return .5 + (b < 2 ? .3 * b / 2 : .3); };
        for (int i = 0; i <= 1000; i++) t.step(i * .005, v(i * .005), .5, i > 0 && i < 1000);
        while (t.read(at, m)) got.push_back(m);
        double worst = 0; for (double b = .01; b < 4.99; b += .003) for (size_t i = 1; i < got.size(); i++) if (got[i].b >= b) { const auto &p = got[i - 1], &q = got[i]; worst = std::max(worst, std::fabs(p.v + (q.v - p.v) * (b - p.b) / std::max(1e-9, q.b - p.b) - v(b))); break; }
        check("the take can follow every move", worst < 2e-3 && got.front().kind == ModTape::START && got.back().kind == ModTape::END && got.back().v == .5, worst);
        check("and a knob that stands still costs nothing", got.size() < 410, (double)got.size());
        got.clear(); for (double b : {3.9, 3.95, 0., .05}) t.step(b, .8, .5, true); while (t.read(at, m)) got.push_back(m);
        check("the loop's wrap starts anew, and the end before it stays", got.size() == 3 && got[1].b == 3.95 && got[2].kind == ModTape::START && got[2].b == 0, (double)got.size());
        for (int i = 0; i < 20000; i++) t.step(1 + i * .005, i & 1, .5, true); int n = 0; bool ok = true; while (t.read(at, m)) { n++; ok = ok && (m.v == 0 || m.v == 1); } check("a reader that came late gets the newest ones", ok && n > 3000 && n < 4096, n);
    }
    printf("hands_check: %s %d/%d\n", fails ? "FAIL" : "PASS", total - fails, total); return fails ? 1 : 0;
}
