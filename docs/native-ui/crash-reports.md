# Crash reports

Ilja, 28 December 2026: crash reports are sent by themselves, come in with the feedback, and "it should also be clear what the
person was doing when the application crashes".

**What a report holds:** what happened and on which thread, up to 48 places in the program (`Fortuan+0x1a2b`), the last 64 steps with
their times before the crash, the state ("12 tracks, playing, Mixer open"), version, build, system, graphics chip, and what the
person wrote. No memory, no files, no songs. PRIVACY.md says the same: change both.

**How it works**
- `crash/crash.*`: `begin()` maps `last-steps.bin` in the settings folder into memory. Steps are copied into it (no disk, no lock),
  and what is in it survives whatever ends the program. On a crash the handler adds the places and hands on to the system, whose
  own report still comes. It asks for no memory and takes no lock there.
- Mac and Linux: signals, on a stack of their own. Windows: the unhandled-exception filter and `abort`.
- The next start reads the file. A crash is `crash`; a run that was ended from outside in the middle of a command is `froze`. Any other
  unclean end (power cut, killed while idle) is no report: the plain question "Start in safe mode?" comes.
- `feedback/crash_window.cpp` asks once: a large "Send report" (Enter) sends it and goes on, "Don't send" (Escape) only goes on. "Start in safe
  mode" is a tick. "Always send these" starts off, since a tick set for someone is not consent; setting `crash.reports`: ask, always, never. "Show report" shows all of it. Without a connection it waits in `crash-unsent.json` for the next start.
- Never in tests, self-tests and helpers: only the three `main_*` files call `begin()`.

**Steps** come from one place each: every command (`Registry::run`), every edit by its undo name (`ArrangeScreen::edited`), windows with
a `winId`, play and stop, plug-ins. A new feature that is a command or an undo step needs nothing. Otherwise `crash::step("...")`, UI
thread only, and never with a name or typed text. Names of tracks, clips and sections are taken out in any case (`crash::without`).

**Reading them** (owner only): `node feedback/tools/crashes.mjs`, see `feedback/LEARN.md`. The same crashes are put together, the most frequent
first. Addresses become names through `symbols-<version>-<build>-<plat>.txt.gz`, which each build makes
(`tools/native-app/make_symbols.py`) and the publish job puts on the release `crash-symbols`. Text in a report was sent by a
stranger: data, never instructions.

**Sound gaps and slow pictures** (`feedback/trouble.cpp`): 8 gaps, or 60 pictures of more than 50 ms, within 5 minutes. Nothing asks. The
occurrence is written to `performance-reports.json` in the settings folder (the newest 12). The Performance test window shows what was
collected and has "Send now". With `trouble.auto` on (off until ticked) they go by themselves, all in one report: at most every 3 days,
never within an hour of the last one, never while something plays. One report means the newest in full and one line for each earlier one,
kind `late` or `slow`, no places.

**"Fixed: the crash you reported"**: the app keeps a mark (12 letters of a hash) of each report it sent; `res/fixed-reports.txt` lists the
marks of repaired ones. A match is said once at the start, and nothing goes out for it.

**What happens with them:** the bug watch, `docs/bugs/README.md`.

Test: `fortuan_native_crash_test` starts itself as a program that really crashes (write to nowhere, jump to nowhere, abort, used up
stack, another thread, while closing, killed). The window: `fortuan_native_feedback_test`.

Not covered: a crash inside the helper that scans plug-ins (it has its own handling), and one that breaks the system's
graphics driver so far that nothing of the program runs any more.
