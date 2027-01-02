# Play and sing as one instrument

Direction (1 Jan 2027): playing (Shapeshift, the Push live performer) and singing (Voice Effects, the Sing device) are one live
instrument: one clock, one low-delay way to the speakers, one shape of a performance, and takes that are kept teach both.
Everything gets better with every change and nothing that was good gets worse.

## How it is today (read on main, 1 Jan 2027)

| # | Finding | Where |
|---|---|---|
| F1 | The pads' sound is added after the meters, the song's effects and the recording point. The listening stage and the click come before it too. So it is not metered, not kept, not exported, has no song effects and cannot duck with or react to the voice. | `native/engine/thalamus/parts/render.inc` (gLiveSource) |
| F2 | Shapeshift has its own clock that follows the player (`perform/follow_you.h`). The engine's transport does not know it, so tempo-synced effects, the Voice device's "Sing it once" (learned notes by song beat, only while the transport rolls) and recording do not follow the player. | `perform/deck.cpp`, `engine/core/dev_voice.h` (learnedAt) |
| F3 | Pad hits go straight to `Deck::hit`, never `thal::live`, so the automatic small sound card buffer did not engage for pad playing. Fixed with this file: `LiveSource::wanted()`. Not yet measured on a Mac. | `parts/low_buffer.inc` |
| F4 | Learning is separate: `perform/adapt.h` learns timing, variations and shapes from pads; the voice has a take ("Sing it once") and a voice class. Neither sees the other. | |
| F5 | No one check measures delay and sound of both ways after a change. | `tests/voice_check.cpp`, `app/tests/perform_test.cpp` |

## Jobs (in this order; one pull request each, tests with each, update `docs/framework-map/map.json`)

**J1. Research and second design review** (ChatGPT Astra medium; Gemini the same question, independently).
Question: the lowest-delay, best-sounding way to improve live singing with a small neural network (pitch, timbre, breath) on a
normal computer (real measured delays of current open methods, licences compatible with GPL-3.0), what must wait for replay, and what
this table misses or could arrange closer together. Write `docs/live/research.md` with sources; mark guesses.

**J2. One clock** (ChatGPT Sol medium; listening checks Astra).
The engine gets a "performed clock" (beat, bpm, steady-clock time, rolling), written without locks by whoever leads (the transport
when it rolls, else Shapeshift). `RenderContext` reads it, so tempo-synced effects and "Sing it once" follow the player. With
Shapeshift off, renders are sample for sample as before.

**J3. One way to the speakers** (ChatGPT Sol medium).
The pads' sound goes into the mix before the meters, as a source that can take the song's master effects, is metered, and is in
what is kept and bounced live. Keep it a setting ("Pads through the mix", on) and add no delay: look-ahead on the master is
skipped for it or reported. Pads alone with no master effects must stay sample exact (`perform/stage.h`).

**J4. Delay and sound test after every change** (ChatGPT Sol medium).
A headless test in CI that fails when a change makes things worse: samples from pad hit to first sound, Voice Effects delay in every
mode (Low delay stays 4 ms), the small buffer engaging for pads, and stored sound measures (level, null against a stored render
within a tolerance) for one voice phrase and one pad pattern. A worse number needs a reason written in the change.

**J5. One shape of a performance, and kept takes teach it** (design ChatGPT Astra medium, then build; Claude checks after 2 Jan).
One stored record per performance: notes or hits with beat, strength, timing habit (from `follow_you`), pitch curve and loudness.
Pads write it from `perform::Deck::heard`, the voice from the Sing tracker (`instruments/sing_front.h`). A kept take (the user
keeps it, nothing is learned from thrown-away takes) feeds both: the pads' timing habit helps the voice expect the next note,
the sung take feeds "Sing it once". Stays on this computer. Forget and Undo from day one.

Built on 2 Jan 2027, the live half (for 1.874):
- **Your playing**, a modulator (`core/hands.h`, app side `song/hands.cpp`). Five numbers describe the playing: how many notes, how hard,
  how high, how long, how much pressure. A knob turned while somebody plays becomes a moment of that route; the engine reads the moments
  as a weighted mean (at most 48, 0.4 microseconds a block). Measured: a change in the playing moves the knob in the next block (2.7 ms),
  one moment is enough. It lives in the route ("ex"), so save, undo, copies and export have it. Learning is a toggle; nothing is random.
- **Learns you** in Voice Effects (`core/note_sense.h`): which note follows which, counted while the singer hears themselves through it.
  It only leans the choice between two notes. Measured with a made-up singer up to 65 cents off: wrong notes from 10.1 to 2.8 percent.
  Kept with the take ("mem"), so playback and export are what was heard. New Voice Effects start with Low delay.
- **Tried on real voices, 2 Jan 2027 (for 1.878).** The made-up singer flattered "Learns you". On 40 recorded solo singers
  ([vocadito](https://zenodo.org/record/5578807), Bittner and others, CC BY 4.0; the recordings are not in this repository) the time on a
  wrong note, against the notes two people wrote down, was 21.1 percent without learning and only 19.2 on the third take. Now
  (`NoteBelief`: how likely each of the nine nearest notes is, kept up to date every millisecond, with the learned order as what to
  expect) it is 18.2, and the jumps inside one note go from 3947 to 2912. The first take gains little (20.4). Three of the 40 singers
  are worse off by the third take, one of them by 2.7 points. A new note sung within 28 cents is never taken away (`voice_check`).
  Knowing each whole note beforehand, which live singing cannot, would give 4.8; the two people differ by a half step in 1.6.
  Tried without gain: following the singer's own tuning, trusting a gliding pitch less, learning only from the middle of a note.
- **It proves itself first** (`NoteJudge`, 2 Jan 2027, after Ilja's "better literally in all ways"). Three of the 40 were worse off. What
  was sung between two pauses or clear steps is one note, its mean says which was meant, and the device adds up how much longer the
  learned way held it than the nearest note did. Only from 500 ms of gain on, or when it foretells the notes very well, is it heard.
  Whole recordings, against both people's notes: nobody worse in the first, second or third take (mean of both, limit a quarter point);
  third take 21.1 to 19.2 and 24.0 to 21.5 percent wrong, jumps 3950 to 3381. The price is one point of the gain and a later start.
  The same singers begun at other places: none worse in the first take, none to two of 40 later, by up to 1.8 points. Singers outside these 40: not tried.
- **Lessons fit the player** (`hands::fit`): each moment reaches half way to the next one, at most .16 and at least .04 of the range.
  With a simulated player the knob's error after 10 lessons went from .160 to .113 for somebody who uses a quarter of the range,
  from .111 to .080 for half of it, and stayed the same (.067) for all of it. No person has tried it.
- **Listens to the Shapeshift pads** (`LiveSource::played`, `Src::pads`): a hit is heard by the modulator one block after it sounds. It says
  nothing of how long a pad is held or pressed, which the pads do not tell the deck.
- **Kept with the take** (2 Jan 2027, 1.880): the engine writes where the pads put a knob, at the song's own beats, into a ring
  (`core/mod_watch.h` `ModTape`; only changes, the sound thread never waits). `song/pad_moves.*` turns it into the knob's automation:
  `files/record.cpp` for a take (same undo step), `ArrangeScreen::padsStep` while automation is recorded (not in Trim). On a knob with a lane
  the pads count from the lane, and 1.5 s after the last hit they let go (`Ear::stir`), so the lane plays alone and an export is the same.
  Not covered: a new song recorded while Live plays (`files/live_rec.h`).
- Not built: the tap timing habit for the voice, and learning from kept takes only (a turned knob is already a decision of the hand).

## Rules for every job
- Never make something good worse: J4's numbers first, then J2, J3, J5.
- The sound thread takes no memory and never waits.
- Live correction of sung pitch needs a moment of listening; the deeper polish happens on replay.
- After each job, write here what was measured, what was not, and what was learned.
