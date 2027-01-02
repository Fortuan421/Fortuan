// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// What a modulated knob gets right now, for the picture (Fortuan Native, 25 Dec 2026). The app and the engine are one program, so
// the audio thread only leaves its numbers here and the picture reads them: a list written as text would be late and cost more.
// A slot is found by its name on the thread that takes commands (or the picture's); the audio thread holds the slot itself.
#pragma once
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>

namespace al {

// What the pads did to a knob, for the take (2 Jan 2027): the sound thread writes where the knob stood at which beat of the song, the
// app reads it while it records (song/pad_moves.h) and keeps it as automation. Only while the pads move it, and only where it
// changed, so a reader may be seconds late.
struct ModTape {
    enum { START = 0, GOES = 1, END = 2 };
    struct Move { double b = 0, v = 0, base = 0; int kind = GOES; };   // beat, where the knob stood, where it stands without the pads
    static constexpr uint64_t N = 4096;
    struct Cell { std::atomic<double> b{0}, v{0}, base{0}; std::atomic<int> kind{GOES}; };
    std::unique_ptr<Cell[]> c{new Cell[N]};
    std::atomic<uint64_t> w{0};
    bool on = false; double lb = 0, lv = 0, pb = 0, pv = 0, pz = 0;   // lb, lv: written last, pb, pv: seen last; the writer's own: one thread at a time renders a knob
    void put(double b, double v, double base, int kind) {
        const uint64_t i = w.load(std::memory_order_relaxed); Cell& x = c[i % N]; x.b.store(b, std::memory_order_relaxed); x.v.store(v, std::memory_order_relaxed);
        x.base.store(base, std::memory_order_relaxed); x.kind.store(kind, std::memory_order_relaxed); w.store(i + 1, std::memory_order_release); lb = b; lv = v;
    }
    void step(double b, double v, double base, bool moves) {   // once a quantum while the song plays
        if (!moves) { if (on) { stood(); if (b < pb || b - pb > .25) put(pb, pz, pz, END); else put(b, base, base, END); } on = false; return; }
        if (!on || b < pb || b - pb > .25) { if (on) stood(); on = true; put(b, v, base, START); }   // (the loop's wrap and a jump start anew)
        else if (std::fabs(v - lv) > 5e-4) { stood(); put(b, v, base, GOES); }
        pb = b; pv = v; pz = base;
    }
    void stood() { if (pb != lb) put(pb, pv, pz, GOES); }   // it stood still until the last quantum
    bool read(uint64_t& at, Move& m) const {   // the next one after `at`; what was written over meanwhile is skipped
        for (;;) {
            const uint64_t n = w.load(std::memory_order_acquire); if (at >= n) return false;
            if (n - at > N - 64) at = n - (N - 64);
            const Cell& x = c[at % N]; m = {x.b.load(std::memory_order_relaxed), x.v.load(std::memory_order_relaxed), x.base.load(std::memory_order_relaxed), x.kind.load(std::memory_order_relaxed)};
            std::atomic_thread_fence(std::memory_order_acquire); if (w.load(std::memory_order_relaxed) - at >= N) continue;
            at++; return true;
        }
    }
};
struct ModWatch {
    static constexpr int N = 32;
    std::unique_ptr<ModTape> tapeOwn; std::atomic<ModTape*> tape{nullptr};   // only where the pads move a knob (modTape)
    std::atomic<double> v[N] = {};
    std::atomic<long long> ms{-1};   // when it was written last (-1: never)
    static long long clock() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
    void put(const double* x, int n) { for (int i = 0; i < n && i < N; i++) v[i].store(x[i], std::memory_order_relaxed); ms.store(clock(), std::memory_order_release); }
    bool fresh() const { const long long t = ms.load(std::memory_order_acquire); return t >= 0 && clock() - t < 250; }   // the engine is at it
};
struct ModWatches { std::mutex m; std::map<std::string, std::weak_ptr<ModWatch>> list; };
inline ModWatches& modWatches() { static ModWatches w; return w; }
inline std::shared_ptr<ModWatch> modWatch(const std::string& name, bool make) {   // make false: null when no engine writes it. Not on an audio thread
    ModWatches& W = modWatches(); std::lock_guard<std::mutex> l(W.m);
    auto it = W.list.find(name);
    if (it != W.list.end()) if (auto s = it->second.lock()) return s;
    if (!make) return nullptr;
    if (W.list.size() > 4096) for (auto i = W.list.begin(); i != W.list.end();) i = i->second.expired() ? W.list.erase(i) : std::next(i);
    auto s = std::make_shared<ModWatch>(); W.list[name] = s;
    return s;
}
inline void modTape(ModWatch& s) {   // not on an audio thread
    std::lock_guard<std::mutex> l(modWatches().m);
    if (!s.tapeOwn) { s.tapeOwn = std::make_unique<ModTape>(); s.tape.store(s.tapeOwn.get(), std::memory_order_release); }
}

}  // namespace al
