# Wishes on the song

Ilja, 31 Dec 2026: mark a part of the song and say what should happen there ("I like this, I want more", "this synth keeps
building into the drop, and on the drop it stays at the build and keeps going"). A framework for that, built together.

## The loop
1. **Point**: a marked range (the Marquee), later also "I like this" while listening.
2. **Say**: a menu entry, or words to the assistant.
3. **Change**: ordinary clips and automation on the user's own tracks. One undo step.
4. **Compare**: versions A / B with the assistant's usual cards.
5. **Remember** (not built): the wish stays on its part and is applied again when the drop moves.

## Built
| Wish | Where | Code |
|---|---|---|
| Keep Going Into Drop | range menu; "keep this synth going into the drop". Your own stays on; versions to hear: Echo, Comes back, Thinner, All the way | song/carry.{h,cpp} |
| Other Ways | range menu; "other ways for this part". The marked part in place, your own stays on: Breath (last beat silent), Comes back (silent first half), Thinner, Octave up, Jumps (a few notes an octave up), Swapped hits (drums). Never a speed change (Ilja). Only what would change something is offered | song/carry.{h,cpp} |
| Keep Rising Into Drop | range menu; "keep it rising" (version B by words) | song/carry.{h,cpp} |
| More of this | "more of this": A repeats the marked time; B and on carry just what stands out in it | ai/skills_arrange.cpp |

**Carry rules** (`song::carryOn`)
- How far: to the end of the section that starts at the range's end (`carryUntil`), else 8 bars.
- What repeats, per track: the shortest of 1, 2, 4, 8 bars that is there twice; a part that gets busier keeps its last bar;
  else up to 4 bars. One clip over the whole stretch comes as a repeating clip.
- A silence before the end that the bar before it did not have is closed; so is a volume line that drops to silence there.
- The track's automation holds the value the build ended on until the new part ends, then runs on as before. Rising: it
  moves on for half the way, then holds.
- A clip envelope that climbs or falls over the repeated stretch is held at its end value in the copies.
- A held sound (a pad drone: nothing new starts in the repeated stretch) is not repeated: its note is made longer.
- An FX synth effect drawn over its note's length (riser, sweep) is left alone when it is one held note: a longer note
  would make its build quieter. Holding its peak needs the engine (not built).
- A track that does not play in the build is left alone. Locked clips stay.
- Versions (`carry()` in ai/skills_arrange.cpp): Echo (last beat repeats as fading notes, not offered where the drop has its
  own notes), Comes back (silent up to 4 bars), Thinner (off-beat notes out, softer; only where there are any), All the way.
  A version that would sound like nothing is not offered. What is kept comes first next time (pref `carry.picks`).
- Marked automation rows alone work too: every marked lane is held.
- What stands out (`standsOut`): up to two tracks that only play here or are busier than in the same stretch before, and
  the knobs that move here. Found from notes and automation, not by listening.
- Test: `fortuan_native_carry_test` (ctest `carry`).

## Next ideas (not promised to users)
- Draw a tension line over a part; the tracks follow it.
- Tap "I like this" while it plays (also a Push pad): the last bars are marked.
- Pinned wishes that follow the arrangement.
