// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// "Your playing": a modulator that learns live how somebody plays (2 Jan 2027; docs/live/one-instrument.md).
//
// Ear follows a track's notes, or the sound that goes into it, and says in five numbers from 0 to 1 how it is played now: how
// many notes, how hard, how high, how long they are held, how firmly they are pressed. Moment is such a place with the spot the
// hand gave a knob there. read() gives the knob's place for the way it is played now: the moments near it count most (kernel
// regression), and where nothing was learned yet, playing more and harder moves the knob by its depth. One moment is enough to
// learn from, there is no training to wait for, and the cost is the same every quantum (at most MOST moments).
//
// Nothing here allocates, waits or reads text after the graph is built. No random numbers and no clock: the same notes give the
// same movement again, in an export too.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

namespace al::hands {

enum { MANY, HARD, HIGH, LONG, FIRM, N };   // the five numbers
constexpr int MOST = 48;                    // moments a knob remembers
constexpr double WIDE = .16, SLIM = .04;    // how far a moment reaches: half way to the next one, within these
constexpr double DOUBT = .03;               // the weight of what nobody taught
constexpr double SAME = .1;                 // a new moment this near an old one takes its place

struct Moment { double f[N] = {}; double v = 0, r2 = WIDE * WIDE; };   // v: where the knob stood, 0..1; r2: its reach, squared (fit)

inline double apart(const double* a, const double* b) { double s = 0; for (int i = 0; i < N; i++) s += (a[i] - b[i]) * (a[i] - b[i]); return s; }
inline double clip(double x) { return x > 0 ? std::min(1.0, x) : 0; }   // (also takes a number that is none)
inline double lively(const double* f) { return clip(.5 * f[MANY] + .5 * f[HARD]); }

// Each moment's own reach, after the list changed and not while it plays. Somebody who plays everything softly, or all in one
// octave, teaches moments that stand close together: each then reaches less far, so their small differences count in full.
inline void fit(std::vector<Moment>& L) {
    for (Moment& m : L) {
        double d = 1e9; for (const Moment& o : L) if (&o != &m) d = std::min(d, apart(m.f, o.f));
        m.r2 = std::max(SLIM * SLIM, std::min(WIDE * WIDE, .25 * d));
    }
}
// what it adds to a knob that stands at `base`; depth: how far playing at full strength moves it where nothing was learned
inline double read(const std::vector<Moment>& L, const double* f, double base, double depth) {
    double least = 1e9, w = DOUBT, s = DOUBT * depth * lively(f);
    for (const Moment& m : L) least = std::min(least, apart(m.f, f));
    least *= .25;   // between two far ones a moment reaches as far as it has to
    for (const Moment& m : L) { const double k = std::exp(-.5 * apart(m.f, f) / std::max(m.r2, least)); w += k; s += k * (m.v - base); }
    return s / w;
}
// one more moment. Near an old one it takes its place, and a full list gives up the two that stand closest together
inline void learn(std::vector<Moment>& L, const Moment& m) {
    size_t at = L.size(); double best = SAME * SAME;
    for (size_t i = 0; i < L.size(); i++) if (const double d = apart(L[i].f, m.f); d < best) { best = d; at = i; }
    if (at < L.size()) { Moment q = m; for (int i = 0; i < N; i++) q.f[i] = .5 * (m.f[i] + L[at].f[i]); L.erase(L.begin() + (long)at); L.push_back(q); fit(L); return; }
    L.push_back(m);
    if (L.size() <= (size_t)MOST) { fit(L); return; }
    size_t a = 0; best = 1e9;   // the older one of the closest two goes
    for (size_t i = 0; i < L.size(); i++) for (size_t k = i + 1; k < L.size(); k++) if (const double d = apart(L[i].f, L[k].f); d < best) { best = d; a = i; }
    L.erase(L.begin() + (long)a); fit(L);
}

struct Ear {
    double rate = 0, hard = 0, high = .5, lng = 0, rest = 1e9;   // rest: ms since something was played
    double pw = 0, slow = 0, wait = 0, hz = 0; bool on = false;  // the sound: its power, its level a moment ago
    double f[N] = {0, 0, .5, 0, 0};                              // smoothed: what read() takes
    double awake = 0;                                            // the pads: 1 while they are played, 0 a moment later (stir)
    void note(double vel, double pitch) {
        const bool first = rest > 1500; vel = clip(vel); const double p = clip((pitch - 24) / 84);
        rate += 1 / 1.2; hard = first ? vel : hard + (vel - hard) * .6; high = first ? p : high + (p - high) * .5; rest = 0;
    }
    // a quantum of sound (a track without an instrument): mean power, how often it crosses zero a second
    void sound(double power, double crossings, double dt) {
        pw += ((std::isfinite(power) ? power : 0) - pw) * (1 - std::exp(-dt / 10));
        const double l = clip((10 * std::log10(pw + 1e-12) + 54) / 48);
        on = l > .1; hz += (crossings / 2 - hz) * (1 - std::exp(-dt / 30)); wait -= dt;
        const double p = clip((69 + 12 * std::log2(std::max(20.0, hz) / 440) - 24) / 84);
        if (on && l > slow + .12 && wait <= 0) { note(l, 24 + 84 * p); slow = l; wait = 70; }
        else if (on) { const double k = 1 - std::exp(-dt / 120); hard += (l - hard) * k; high += (p - high) * k; rest = 0; }
        slow += (l - slow) * (1 - std::exp(-dt / (l > slow ? 60 : 150)));
    }
    // Pads that play a song hold a knob only while they are played: 1.5 s after the last hit it goes back to its own value, or to its
    // lane, where a take kept what they did
    void stir(double dt) {
        const bool up = rest <= 1500; awake += ((up ? 1 : 0) - awake) * (1 - std::exp(-dt / (up ? 8 : 250)));
        if (awake < 1e-3) awake = 0;
    }
    void step(bool held, double press, double smooth, double dt) {
        rate *= std::exp(-dt / 1200); if (rate < 1e-9) rate = 0;
        lng += ((held ? 1 : 0) - lng) * (1 - std::exp(-dt / 400));
        if (held) rest = 0; else { rest = std::min(1e9, rest + dt); hard *= std::exp(-dt / 1500); if (hard < 1e-9) hard = 0; }
        const double to[N] = {rate / (rate + 4), hard, high, lng, clip(press)}, k = 1 - std::exp(-dt / std::max(.1, smooth / 3));
        for (int i = 0; i < N; i++) { f[i] += (to[i] - f[i]) * k; if (std::fabs(f[i]) < 1e-9) f[i] = 0; }
    }
};

}  // namespace al::hands
