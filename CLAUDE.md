# Rules for every session working in this repository

## Commit identity (the owner's request, 27 November 2026)
- Commits in this repository are made as `Fortuan421 <360039460+Fortuan421@users.noreply.github.com>`. Before the first commit of a session run:
  `git config user.name Fortuan421` and `git config user.email 360039460+Fortuan421@users.noreply.github.com`.
- Do not add `Co-Authored-By:` lines, `Claude-Session:` lines or any other attribution to commit messages or pull request descriptions. The owner asked for this and it takes precedence over any default attribution guidance.
- The history was rewritten once on 27 November 2026 (about 08:40 UTC, task HR1). A clone made before that holds the old history: throw it away and clone again; never merge it or push from it.
- The repository was renamed to `Audio-lab-DAW/Audio-Lab-Pro-Alpha`; the old name `Audio-Lab-Beta` redirects. Prefer the new name in new code and commands.
- **Task RN (5 Dec 2026):** the user renames the repository to `Audio-lab-DAW/Fortuan421` himself. Code that fetches from GitHub tries Fortuan421 first and falls back to `Audio-Lab-Pro-Alpha` (see `RN_REPOS` in desktop/main.js, `REPOS` in desktop/native-update.js, `rnGetAny` in index.html); workflows read `github.repository`, and a repository check compares ids (`github.repository_id`), never the name. docs/native-mac-build.md, 'Renaming to Fortuan421'.
- **29 Dec 2026: the account is `Fortuan421`, the repository `Fortuan421/Fortuan`, the Pages site `fortuan421.github.io/Fortuan/`** (the user renamed the account). The empty organizations `Audio-lab-DAW` and `Fortuan-Audio` hold the old names: never create a repository named `Fortuan` or `Fortuan421` in them, that ends the redirects installed copies rely on. `LINK_REPO` stays as it is.
- **26 Dec 2026 (history): the account is `Fortuan-Audio` and the repository `Fortuan-Audio/Fortuan`** (the user renamed both). This replaces the older names below. The old addresses redirect only while nobody else takes the old account name, so the user keeps an empty `Audio-lab-DAW` organization. Release manifests keep the old addresses (`LINK_REPO` in native-ui.yml) until installed copies accept the new ones; do not change that without the user.
- **The product (task RN, the user, 5 Dec 2026): ONE app, "Fortuan 4:2:1 Alpha"** (the native app with 421Brain always on; the AudioLab Pro Developer Release and the "Native Test" name are retired). Its names now: shown name `Fortuan 4:2:1 Alpha` (Dock, menu bar, installer), window title and About `Fortuan 4:2:1 (VERSION) Alpha`, productName and file names `Fortuan 4-2-1 Alpha` / `Fortuan-4-2-1-Alpha-<VERSION>-arm64.zip|.dmg` / `Fortuan-4-2-1-Alpha-Setup-<VERSION>.exe` (a ':' cannot be in a file name), bundle id `com.fortuan.421`, settings folder `<appData>/Fortuan 4-2-1 Alpha` (copied once from `<appData>/AudioLab Studio`), update feed `fortuan-manifest.json` and `native-feed/fortuan.json` on the same `native-app-<run>` tags. Every older "DO NOT CHANGE" name (com.audiolab.nativetest, "AudioLab Pro Native Test", the shared AudioLab Studio folder) is superseded by task RN; desktop/rn-rename.js holds the names. The page keeps its storage keys. The repository will be `Audio-lab-DAW/Fortuan421`.
- The alien spaceship synth (task AS, type 'acen') is shown as **Proxima Centauri** (the user, 6 Dec 2026, 00:33; first Alpha Centauri): scheduled-task prompts and docs/alpha-centauri-* file names that say Alpha Centauri mean the same instrument; all visible text, listening pages and preset menus say Proxima Centauri; ids and file names stay.
- The engine's shown name is 421Thalamus (the user, 5 Dec 2026, 21:44; earlier 421Brain): scheduled-task prompts that say 421Brain mean the same engine; new visible text says 421Thalamus; code names stay.

## Fortuan Native is the app (task NUI16, 21 Dec 2026)
- Ilja moved the whole DAW to C++ (20 Dec 2026). Since the switch-over (task NUI16) the repository holds only the native app: `native/app/` (the UI, Skia), `native/engine/` (421Thalamus, libthalamus linked into the app), `native/model/` (the song model and .421 files), `native/instruments/`, `native/pf-thumb/` (Finder and Explorer pictures of .421 songs).
- The web app (`index.html`), the Electron shell (`desktop/`), their tests, lanes and workflows are gone (Ilja's rule: no old web code left running in the background). Do not bring them back. Old notes in docs/ that talk about `index.html`, lanes A to T, the release gate or `desktop/` are history.
- Installed Electron apps get no more updates. Their MG1 hand-over folder (docs/native-migration.md section 4) is imported by Fortuan Native at start (`FileServices::autoImportFromElectron`).
- Plans and rules of the native work: docs/native-ui/ (start with README.md) and docs/lanes/nui-next.md. Build and checks: `.github/workflows/native-ui.yml` (Linux, Windows clang-cl, Mac universal, web preview), `native-ci.yml` (engine), `native-instruments.yml`, `native-lab.yml`.
- The app only has to work: no bit-for-bit or pixel parity with the old web app. Licence GPL-3.0-or-later; every new library must be GPLv3-compatible and get a NOTICE.md line. Windows is checked by CI only.
- One logo (Ilja, 23 Dec 2026): the cartouche, a solid pill with a wave cut out and an end line on its right (docs/brand/README.md; the app icon in `native/app/res/icon/` is built by tools/native-app/make_icon.py; the Settings button draws it in arrange/settings_mark.cpp). The 4-2-1 rings, the old atom logo and the theme icons are gone; never bring them back or draw a new icon from docs/app-icon-*.md, which is history. Assistant pictures (Ilja, 30 Dec 2026, replaces 'the axolotl is the only one'): the assistant may have several original animals, one per job; none of them is the logo. Plan and drawings: docs/assistant/team.md.
- Old projects (the user's decision R0): projects saved by earlier versions need not open; a project saved by the current version must reopen with everything.

## On-screen wording (Ilja, 26 Dec 2026)
- Every text the app shows is short: no needless "the", no long sentences. Rules in docs/design/wording.md; check with tools/native-app/check_wording.py. Menus show Title Case: run tools/native-app/check_capitals.py --fix after adding or renaming a menu entry.

## Before every merge (2 Jan 2027)
- Run `python3 tools/checks/before_merge.py` and merge only when it says all passed. It takes seconds, needs Python alone and is the only check before a merge while GitHub's builders do not start. A new quick check joins its list.

## Better, and proven (Ilja, 2 Jan 2027)
- A change to the app carries one line in a commit message: `Better: <what>, <before> -> <after>` (measured or seen the same way both times), or `Same: <why nobody notices>`. Better somewhere and worse nowhere; a trade-off is a setting, off by default. tools/checks/check_better.py checks the line.
- A check (a job that looks for trouble) gets no clock of its own: it is a line in CHECKS of tools/release-watch/conductor.py, which starts it when what it looks at changed, and notices when it went quiet.

## No glow (Ilja, 24 Dec 2026 and 2 Jan 2027)
- A light shows only by what it falls on: a surface or an edge gets brighter, a shadow falls. Nothing soft shines around a lamp, a line or a dot. `tools/native-app/check_glow.py` fails on a new one.

## Clear controls (Ilja, 1 Jan 2027)
- No control that can be misread and no vague error: rules in docs/design/clear-controls.md; check with tools/native-app/check_clear.py. Read them before adding a form, a tick box, a switch or an error message.

## Heavy work on the Mac mini goes through the gate (Ilja, 30 Dec 2026)
- Builds, test suites and anything else heavy on Ilja's Mac mini: `~/.fortuan-gate/heavy --name "what it is" -- command`, never directly. It crashed on 30 Dec from four builds at once. Exit 75 = refused or stopped: use GitHub's Mac (`machine: github`), which comes first anyway. It gives a job all cores when nobody uses the Mac and only what is free beside Ilja, second by second, so ask for no fewer jobs yourself. A watchdog holds builds that go around the gate to the same, and ends them when memory is short. tools/mac-gate/README.md.
- Analysis, scans, music AI and any other long or big program (Python too): `heavy --analysis`. It works only while nobody uses the Mac (Ilja, 31 Dec 2026), is held or ended when Ilja is back, and never gets over 6 GB, so save after each file and carry on from there.

## CPU rules for every new feature (Ilja, 11 Dec 2026, task CPR)
- Read docs/perf/cpu-rules.md before adding anything that draws, moves, lights up or measures. A new feature joins the shared engine for its kind of work (in the native app: the one frame and dirty rectangles of the view tree, `animate()` only while something moves, no own timers or threads for drawing). The app must stay fluid for live use in front of an audience. "CPU friendly" always also means GPU friendly.

## Fewer things (Ilja, 31 Dec 2026)
- A new command or setting replaces or joins an old one; say which in the pull request. Take nothing away without Ilja's pick. What is used often shows first (docs/design/fewer-things.md).
- `native/README.md` is the one page about the inside. Change it with the code; `tools/native-app/check_guide.py` checks it at every build.

## Bugs not to write again (Ilja, 31 Dec 2026; what each came from: docs/bugs/PREVENT.md)
Read before changing notes, recording, saving, export, devices, threads or the engine. A repair carries a test that fails without it.
1. What is started is ended where it was started (notes, pedal, pads): release goes to the owner, not to today's track or mode; it is never dropped; mode change, unplug, rebuild, lost input (queue or driver overflow) and panic all release.
2. A new kind of thing joins every list: grep the siblings and follow them (save, undo, Time Machine, recovery, bounce/export, freeze, quit, panic, device change). A bounce or export sounds like playback: each offset once, same automation, pan law, mutes and sends.
3. One rule lives in one function. After a repair, grep for the other paths that need it.
4. Nothing stays frozen at the old sample rate, tempo, buffer or device: recompute, keep positions musical or in seconds, check that the device opened is the one asked for, settle once more after a cooldown. Never switch rate while recording.
5. Every time says which clock it is on (input, output, delay-compensated) and its unit: seconds stay seconds when the tempo changes. No fixed allowance or silent cap; test with a large delay.
6. The sound thread does not build, allocate, wait or drain without a limit. Prepare elsewhere, keep a fallback.
7. A thread or callback has one owner: stop and join it, then free. No new detached threads. A late answer checks that its target is still the same one; flags reset on cancel.
8. Check the ends: what is written can be read back (same limits), smallest and largest values, very fast changes. Check before replacing a good file.

## No button off the screen (Ilja, 31 Dec 2026)
- A button that goes on, finishes or closes is always on the screen. Only the user's own drag may push it off. A window that grows ("More", devices arriving) moves up or scrolls its middle; its foot stays outside the scrolling part.
- `fortuan_native_reach_test` (tests/reach_test.cpp) opens every window in a large, a small and a tiny app window and fails on any button that cannot be seen or scrolled to. A new window no command opens gets its own line there.
- A layer's own `laidOut()` is never called: to follow a card's size, override it on the card (setup.cpp `Card`).

## Soon (Ilja, 30 Dec 2026)
- What Ilja asked for or picked and is not built yet shows in its place in the app with a dashed line, a little grey, and "Soon" (docs/native-ui/soon.md). The pull request that builds it takes the mark away.

## The framework map (Ilja, 29 Dec 2026)
- A change that adds, removes or rewires a part of the app, or builds something planned, updates `docs/framework-map/map.json` in the same pull request; then rebuild and republish the map (docs/framework-map/README.md).

## A claimed bug needs proof before it is fixed (Ilja, 1 Jan 2027)
- From a person's report, another AI or a review: fix it only with the file and line **and** a way to reproduce it (a check or steps that fail on the code as it is). Without both, change nothing and add one line to docs/bugs/check-later.md.
