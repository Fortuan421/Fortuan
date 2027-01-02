// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "frame/settings.h"
#include "core/live_parts.h"
#include "core/pointers.h"
#include "core/ui/glass_windows.h"

namespace fn::frame {
namespace {
using R = SettingRow;

R T(std::string id, std::string label, bool def, std::string hint = "", std::string kw = "") {
  R r; r.kind = R::Toggle; r.id = std::move(id); r.label = std::move(label); r.hint = std::move(hint); r.def = def; r.keywords = std::move(kw);
  return r;
}
R C(std::string id, std::string label, std::string def, std::vector<std::string> opts, std::string hint = "", std::string kw = "") {
  R r; r.kind = R::Choice; r.id = std::move(id); r.label = std::move(label); r.hint = std::move(hint); r.def = def; r.options = std::move(opts);
  r.keywords = std::move(kw);
  return r;
}
R S(std::string id, std::string label, double def, double lo, double hi, double step, std::string unit, std::string hint = "", std::string kw = "") {
  R r; r.kind = R::Slider; r.id = std::move(id); r.label = std::move(label); r.hint = std::move(hint); r.def = def; r.lo = lo; r.hi = hi; r.step = step; r.unit = std::move(unit); r.keywords = std::move(kw);
  return r;
}
R N(std::string id, std::string label, double def, double lo, double hi, double step, std::string unit, std::string hint = "") {
  R r = S(std::move(id), std::move(label), def, lo, hi, step, std::move(unit), std::move(hint)); r.kind = R::Number;
  return r;
}
R X(std::string id, std::string label, std::string def, std::string hint = "") {
  R r; r.kind = R::Text; r.id = std::move(id); r.label = std::move(label); r.hint = std::move(hint); r.def = def;
  return r;
}
// button: what its button says (none = "Open…")
R A(std::string cmd, std::string label, std::string hint = "", std::string button = "", std::string kw = "") {
  R r; r.kind = R::Action; if (!button.empty()) r.options = {std::move(button)}; r.id = std::move(cmd); r.label = std::move(label); r.hint = std::move(hint); r.keywords = std::move(kw);
  return r;
}
std::vector<std::string> toolColours() {
  std::vector<std::string> v = {"own|Own colours", "white|White", "black|Black"};
  if (const char* on = std::getenv("FORTUAN_SYSTEM"); on && *on) v.push_back("pointer|As pointer");
  return v;
}
// "1|Fortuan", "2|Round", ...; first = what 0 is
std::vector<std::string> numbered(const std::string& first, const std::vector<std::string>& names) {
  std::vector<std::string> v = {"0|" + first};
  for (size_t i = 0; i < names.size(); ++i) v.push_back(std::to_string(i + 1) + "|" + names[i]);
  return v;
}
R I(std::string id, std::string label, std::string kw = "") {
  R r; r.kind = R::Info; r.id = std::move(id); r.label = std::move(label); r.keywords = std::move(kw);
  return r;
}
R H(std::string label) { R r; r.kind = R::Header; r.label = std::move(label); return r; }
R Rs(R r) { r.restart = true; return r; }

std::vector<std::string> hours() {
  std::vector<std::string> v;
  for (int h = 0; h < 24; ++h) v.push_back(std::to_string(h) + "|" + (h < 10 ? "0" : "") + std::to_string(h) + ":00");
  return v;
}

std::vector<SettingTab> build() {
  std::vector<SettingTab> t;
  t.push_back({"general", "General", {
    // the size of everything comes first (Ilja, 24 Dec 2026: "quite an important thing, it should be easy to find"). Live's
    // first tab begins with its zoom and Bitwig's User Interface page with its scaling
    H("Size and motion"),
    S("look.zoom", "Interface size", 1.0, 0.5, 3.0, 0.05, " ×", "How big everything is"),
    C("look.density", "Density", "dense", {"dense|Dense", "today|Medium", "roomy|Roomy"}, "How tall the tracks are. Tracks you made taller or lower yourself keep their height", "track height compact spacing"),
    T("look.reduceMotion", "Fewer animations", false, "Fades and slides become instant", "motion accessibility"),
    C("look.hdr", "HDR light", "on", {"off|Off", "soft|Soft", "on|Normal", "strong|Strong"}, "On HDR screens playhead and loud peaks shine brighter than white. All else stays as it is", "hdr edr oled brightness glow"),
    T("look.systemMotion", "Follow the computer's Reduce motion and Dim flashing lights", true, "Accessibility settings of the Mac, animation effects on Windows. Off: Fortuan always moves and flashes", "accessibility animation photosensitive"),
    H("Language"),
    C("look.language", "Language", "en", {"en|English", "nl|Nederlands", "es|Español", "de|Deutsch", "fr|Français"}, "Most seen words. Rest stays in English", "taal idioma sprache langue translate translation dutch spanish german french"),
    H("When Fortuan starts"),
    T("general.splash", "Show Fortuan splash screen at start", !std::getenv("FORTUAN_SYSTEM")),
    T("general.startSound", "Start-up sound", !std::getenv("FORTUAN_SYSTEM"), "A short sound each time Fortuan opens. It is in no song", "startup chime jingle boot audio splash arrival"),
    T("general.fullScreen", "Always start in full screen", false, "Off: Fortuan opens as you left it, with the same size and place", "fullscreen maximize window start-up"),
    T("general.startScreen", "Show start screen at start-up", false, "Recent projects, templates, open a file"),
    T("general.restoreSession", "Reopen last song at start", true, "As you left it, unsaved work too", "session reopen last"),
    H("Help on screen"),
    T("general.tooltips", "Show tooltips with short explanations when hovering", true),
    T("general.hints", "Show in the top bar what the thing under the mouse does", true),
    T("general.tourButton", "Help button in top bar", true, "The question mark. F1 works without it too", "guided tour help"),
    T("general.sendSearches", "Send searches without tutorial", false, "Words typed in search of the ? menu, when no tutorial fits. No name, no songs", "privacy help search wish tutorial"),
    T("general.dailyRunCount", "Count this Fortuan anonymously", false, "One flag on the first launch each day. No account or computer ID", "privacy anonymous daily app count"),
    C("crash.reports", "Crash reports", "ask", {"ask|Ask after a crash", "always|Always send", "never|Never"}, "Where in the program and your last steps. Never your songs or their names", "privacy report bug fault problem crashed send"),
    C("trouble.reports", "Performance reports", "ask", {"ask|Ask each time", "always|Always", "never|Never"}, "When the sound had gaps or pictures came late. Fortuan says when it sends one", "privacy report performance dropout stutter lag"),
    C("share.how", "Share what Fortuan learns", "ask", {"ask|Ask now and then", "always|Automatically", "never|Never"}, "How you play: timing and touch. Never your music or name", "privacy learning neural lessons send"),
    A("help.learned", "What Fortuan learned", "See it, and exactly what is shared", "", "privacy learning share"),
    H("Updates"),
    T("general.checkUpdates", "Look for new versions by itself", true, "Tells you when a new version is out", "update upgrade version"),
    T("general.autoUpdate", "Automatic updates", false, "Installs new versions when you close Fortuan", "auto update upgrade install background"),
    A("help.checkUpdates", "Check for updates", "Download and install a new version of Fortuan"),
    H("Notifications"),
    C("general.notifications", "Notifications", "all", {"all|All", "important|Only warnings and errors", "off|Off"}, "What corner cards show"),
    H("Your settings"),
    A("settings.backupNow", "Back up every setting now", "The last 3 backups are kept on this computer. A reset makes one first", "Back up", "backup back up save settings"),
    A("settings.backups", "Settings backups…", "Restore one, compare it with now, or save it as a file"),
    A("customise.save", "Save my customisations as one file…", "To keep, or for another computer. The sound cards are never in it", "Save…", "export settings"),
    A("customise.open", "Open a customisations file…", "You see what it changes before anything happens"),
    A("help.setup", "Set up again…", "The questions of the first start. Keep your settings or not", "", "setup wizard first start welcome"),
    A("view.whatIsChanged", "What is changed", "Every customisation, each with its own way back"),
    A("help.resetAll", "Reset every setting…"),
  }});
  t.push_back({"look", "Look", {
    C("look.theme", "Theme", ui::Theme::kDefault, {}, "Colours of whole app"),
    S("look.shade", "Theme brightness", 0, -2, 2, 1, "", "Same theme, darker or brighter", "lighter dimmer steps"),
    C("look.trackHues", "Track colours with a theme", "full", {"full|Full colours", "theme|Theme's own"}, "Full: bright track colours in every theme. Theme's own: as soft as program it is named after", "cubase live logic fl studio vivid pastel bright deep pure"),
    T("look.follow", "Follow day and night", false, "One theme while the computer is light, another while it is dark", "automatic system appearance light dark mode"),
    C("look.dayTheme", "Theme for day", "light", {}, "Used with “Follow day and night”, while the computer is light", "light mode"),
    C("look.nightTheme", "Theme for night", ui::Theme::kDefault, {}, "Used with “Follow day and night”, while the computer is dark", "dark mode"),
    T("look.stageLive", "Stage in Live view", false, "The Live view puts on Stage, black with quiet writing. Leaving it brings your theme back", "performance black gig"),
    T("look.safe", "Safe for colour blindness", false, "Mute, Solo, Record and levels in colours everyone can tell apart", "daltonism deuteranopia protanopia accessibility"),
    T("look.accentTrack", "Accent follows track", false, "Values and lit buttons take the colour of the selected track", "highlight colour hue"),
    T("look.recolourTracks", "Also recolour tracks in this project", false, "When you pick another DAW's theme with its own track colours", "daw style colours"),
    A("theme.fromPicture", "Theme from a picture…", "Its lightness, its greys and its strongest colour become a theme. A picture dropped on the Theme page does the same", "Choose…", "image photo cover art colours"),
    H("Screen"),
    C("screen.kind", "Kind of screen", "auto", {"auto|Found by itself", "lcd|LCD", "qdoled|QD-OLED", "lgoled|LG OLED", "other|Something else"}, "How its red, green and blue dots stand. Every screen keeps its own", "monitor display oled lcd pixel subpixel sharp"),
    C("screen.fringe", "QD-OLED colour fringe filter", "off", {"off|Off", "soft|Soft", "medium|Medium", "strong|Strong"}, "Advanced. Less green above and purple below edges. Works on QD-OLED only", "advanced samsung odyssey green purple magenta fringing subpixel text edges filter"),
    H("Glass windows"),  // one switch a window: put in below, from glassGroups()
    H("Clips"),
    C("look.clipFill", "Clip colour", "pure", {"pure|Pure light", "head|Strong header", "full|Full colour"}, "How much of its track's colour a clip has", "clips pure light strong header solid fill track"),
    S("look.clipAlpha", "Clip transparency", 60, 10, 100, 1, " %", "How strong a clip's own colour is. Lower is more see-through", "clips opacity"),
    H("Note editor"),
    C("look.noteContrast", "Note contrast", "soft", {"soft|Soft", "medium|Medium", "strong|Strong"}, "How far notes, names and lines stand out from the ground", "piano roll eyes calm brightness readable"),
    H("Arrangement grid"),
    S("look.gridBright", "Grid lines brightness", 18, 0, 100, 1, " %", "0 hides them", "arrangement lines"),
    T("look.gridTicks", "Thin lines between beats", true, "", "ticks sixteenths grid"),
    T("look.grid4", "Stronger lines every 4 bars", true, "", "bar lines grid"),
    C("arrange.gridAfter", "Grid after song end", "fade", {"fade|Fade out", "hatch|Fine hatch", "dots|Dots", "bars|Dashed bar lines", "cross|Crosses", "none|Nothing"}, "How the empty space right of the song end is drawn", "outside empty"),
    H("Measuring"),
    T("look.caliper", "Measuring line while dragging", true, "While you drag a clip's edge, a thin line shows its length and start", "caliper length dimension"),
    T("look.lfoOrbit", "LFO orbit", true, "In an LFO's picture: a small orbit, its rate in Hz and, when synced, its phase", "modulator phase degrees hz science"),
    T("look.loudSettle", "Plus-minus on integrated loudness", true, "How far the number could still move. It turns green when it has settled within 0.1 LU", "loudness lufs settled accuracy"),
    T("look.sunrise", "Sunrise on long jobs", true, "A sun rises while a song exports, with a tick every 10 percent", "progress render arc"),
    T("look.gridCross", "Grid coordinates on a key", true, "Hold the ` key: every crossing shows its bar and track number. The corner shows how long a bar is, in seconds", "cross ruler scale bar"),
    T("look.waveScale", "Scale bars on waveforms", false, "On the selected or hovered audio clip: how long a short bar is, and how big 6 dB is", "microscope ms time"),
    T("look.dragChange", "Change while turning a dial", true, "How far it moved, as a small number inside its ring", "delta drag knob start measure"),
    H("Waveforms and drawings"),
    T("look.waveHover", "Quiet waves grow under mouse", true, "Quiet recordings are drawn taller while you point at them. The sound stays as it is", "waveform zoom hover taller"),
    T("look.waveTone", "Low, mid and high in waveforms", true, "Deeper shade where the sound is low, lighter where it is high", "spectrum frequency colour color bass treble tint"),
    T("look.sketches", "Sketch drawings", true, "The faint drawing on \xEF\xBC\x8B Add effect after the last device", "science drawings wave strip"),
    H("Tool pointers"),
    C("pointer.tool", "In your hand", "tool", {"tool|Tool itself", "arrow|Arrow with tool", "cross|Cross with tool", "off|Always an arrow"}, "What a tool looks like over tracks and notes", "cursor mouse pointer scissors pencil eraser"),
    C("pointer.toolSize", "Size", "100", {"100|Normal", "150|Large", "200|Larger"}, "", "cursor mouse pointer big accessibility"),
    C("pointer.toolColour", "Colour", "own", toolColours(), "", "cursor mouse pointer color"),
    T("pointer.clicks", "Ring at every click", false, "For somebody who watches or films", "cursor mouse pointer press show teach"),
    H("While you use a tool"),
    C("pointer.guide", "Guide line", "both", {"off|Off", "time|Time", "both|Time and height"}, "Where it will land", "cursor mouse pointer crosshair snap"),
    C("pointer.text", "Beside pointer", "action", {"off|Nothing", "place|Place", "action|Place and action"}, "Such as 6.2 Cut", "cursor mouse pointer position bar beat label"),
    T("pointer.hideOnDials", "Hide while a dial turns", true, "It stays in its place, and no edge of the screen stops you", "cursor mouse pointer knob lock endless"),
    T("pointer.arrowAgain", "Arrow after one use", false, "Hold Shift to keep a tool", "cursor mouse pointer tool back one shot"),
    H("Preset picker"),
    C("picker.size", "Preset picker size", "full", {"full|Full", "compact|Compact"}, "Compact is smaller and shows fewer presets at once", "preset picker wheel small"),
    T("picker.bounce", "Steps glide", true, "The blue bar and the list glide to the next preset. Off: they jump", "preset picker wheel animation spring"),
    H("Night"),
    S("comfort.nightLevel", "Night", 0, 0, 100, 1, " %", "Whole picture darker and warmer. 0 is off", "dark evening blue light warm brightness eyes saver shift"),
    S("comfort.brightness", "Darkest", 60, 50, 100, 5, " %", "Brightness when Night is at 100 %", "night dim brightness"),
    S("comfort.warmth", "Warmest", 80, 0, 100, 5, " %", "Less blue when Night is at 100 %", "night blue light orange warmth"),
    C("comfort.nightWhen", "When", "always", {"always|All the time", "clock|Between two hours, every day"}, "", "night schedule time clock automatic"),
    C("comfort.nightFrom", "From", "21", hours(), "Used with “Between two hours”", "night schedule start"),
    C("comfort.nightTo", "To", "7", hours(), "Used with “Between two hours”", "night schedule end"),
    H("OLED care"),
    T("comfort.staticDim", "Dim what always stands still", false, "Button signs, track numbers, fader caps and the Map's box at 70 %, against burn-in", "oled burn-in screen static"),
    T("comfort.idleDim", "Dim when nothing happens", false, "After 10 minutes without a key, a click or a move. Never while the song plays or records", "oled burn-in idle screen saver"),
    H("Focus"),
    T("comfort.focus", "Focus", false, "Only arrangement, transport and Map. Turn it off here or with View > Focus and the rest comes back", "distraction calm hide simple"),
  }});
  t.push_back({"layout", "Layout", {
    C("layout.order", "Order, from top to bottom", "arr,fx,tr,map", {"arr,fx,tr,map|Classic", "map,arr,fx,tr|Map on top", "tr,map,arr,fx|Transport and Map on top",
      "tr,arr,fx,map|Transport on top", "arr,tr,map,fx|Devices last"}, "Or drag blocks in picture", "ableton cubase focus preset transport devices"),
    T("layout.headersRight", "Track headers on right", false, "", "side left"),
    H("Map"),
    T("layout.map", "Map (overview of whole song)", true),
    C("layout.mapSide", "Where Map sits", "bottom", {"bottom|Bottom", "top|Top", "left|Left", "right|Right"}, "The same pictures and switches on every side. Also with a right click on the Map: Move the Map", "dock side move left right top bottom visualizer spectrum"),
    T("layout.mapHover", "Hidden Map comes up at its edge", true, "Rest the pointer at the window edge where the Map was. It hides when you leave", "hover hide show overview"),
    T("layout.mapSeveral", "Several Maps at once", false, "One on each side if you like, each with its own pictures and settings. To add or remove one: right-click a Map > Move the Map", "more second two maps dock"),
    H("Visualizer"),
    T("layout.viz", "Visualizer window", false, "The master's spectrogram, spectrum, waveform and levels in their own window. Also: right-click the Map", "spectrogram spectrum waveform levels clipping panel analyser"),
    T("analyser.withEq", "Analyser comes with Pro EQ", true, "Select a Pro EQ or work in it, and its track's spectrum shows beside the Master's. It leaves with the EQ, unless you opened or moved it yourself", "spectrum overlay analyzer automatic open equaliser"),
    H("Floating extras"),
    T("look.tempoOrbit", "Tempo orbit", false, "A small floating orbit with bar and tempo. The inner body goes round once per 4 bars, the outer once per 16. Moves only while the song plays.", "bar beat bpm position"),
    H("Top bar and transport bar"),
    A("view.controls", "Customise buttons", "Hide, rename or move any button of the top bar and transport bar. Transport bar parts can sit left, centre or right", "Customise…", "transport bar edit controls hide rename move island left centre right order"),
    A("view.moveButtons", "Customise transport bar", "Drag parts of both bars, add more from a shelf. Right-click a bar, or hold a button, to start", "Move", "transport bar customise rearrange shelf gap"),
    A("view.controlsReset", "Bring all buttons back", "Every button as it came: shown, with its own name, in its old place", "Reset", "transport bar controls hidden"),
    C("look.mixerButton", "Mixer button", "skyline", {"skyline|Level of every track and master", "sliders|Three sliders beside the left and right level", "line|Name over left and right level", "faders|Faders that follow tracks", "bars|Level bars", "volume|Name and master volume"}, "How the Mixer button in the transport bar looks", "transport bar meter"),
    T("look.barShrink", "Shrink transport bar on small screens", true, "Its parts shrink when the window is narrow. Off: full size, and the bar can be cut off", "transport bar compact"),
    T("look.barWords", "Words on transport bar", false, "A small word under every sign", "transport bar names labels text icons"),
    T("look.barIslands", "Bar as three islands", false, "The transport bar. Off: one bar from end to end. On: three islands of glass with the arrangement between them", "transport bar islands full bar floating split"),
    T("look.barMoreTab", "Bar's hover row", false, "Off: Low latency and Spectrum stand on the transport bar, if you put them there. On: they show in a row above its middle while you point at the faint line there. Click the line to keep the row", "transport bar second row shelf more buttons loop dock spectrum low latency tab grip hover"),
    H("Tracks"),
    C("look.trackColour", "Track colour", "pureLight", {"faint|Faint", "tint|Tint", "pureDark|Pure dark", "pure|Pure", "pureLight|Pure light", "deep|Deeper", "full|Full"}, "How much of its colour a track shows. Selected and sounding tracks show a little more, muted ones none. Deeper and Full: brighter, colour everywhere", "tracks header calm bold vivid strong tint"),
    C("look.trackShade", "Shade contrast", "auto", {"auto|Fits colour", "faint|Faint", "soft|Soft", "medium|Medium", "strong|Strong"}, "How much darker a track's number strip and controls are. Fits colour: strong on Full, soft on others", "tracks header number strip controls darker"),
    S("tracks.width", "Track width", 196, 170, 235, 1, " pt", "Or drag the tracks' edge beside the arrangement. Double-click that edge: 196", "tracks header wider narrower"),
    T("tracks.fxOff", "Effects off button", true, "On every track, after its lanes button", "tracks header bypass fx"),
    T("tracks.phase", "Phase button", false, "On every track, after Effects off", "tracks header polarity invert"),
    T("tracks.devices", "Device count", false, "Under a track's number: how many devices it has", "tracks header instrument effects number"),
    T("tracks.load", "Load line", false, "Under a track's picture, while the song plays: how much processor it needs", "tracks header cpu performance impact"),
    T("tracks.autoMode", "Automation mode letter", false, "Shows W, T, L or Tr beside an armed track", "tracks header write touch latch trim"),
    H("Track controls"),
    A("hdr.window", "Track controls", "The buttons and sliders on every track: drag them where you want them", "Customise…", "header layout mute solo pan volume picture compact"),
    A("hdr.reset", "Put track controls back", "The layout they came with. A track's own layout stays in its song", "Reset", "header layout default"),
  }});
  t.push_back({"audio", "Audio", {
    H("Sound card"),
    C("audio.use", "Sound is for", "own", {"best|Best sound", "live|Playing live", "own|Own settings"}, "Sets sample rate, buffer, upsampling and latency for your sound card", "hifi hi-fi quality dac listening stage low latency preset simple easy"),
    C("audio.output", "Output device", "", {"|System default"}, "", "sound card speakers headphones"),
    C("audio.direct", "Straight to DAC", "auto", {"auto|Automatic: on for DACs", "on|On", "mixed|On, system makes numbers", "off|Off"}, "Only Fortuan plays on it, in its own bits. Other programs are silent there. No sound? Choose the third one", "exclusive hog integer bit-perfect direct dac ifi unmixed wasapi"),
    I("audio.directIs", "What reaches it now", "direct dac exclusive bits khz proof signal path"),
    C("audio.outPair", "Output channels", "0", {"0|1 + 2"}, "Which two outputs of the sound card play", "pair headphones 3 4"),
    C("audio.input", "Input device", "", {"|System default"}, "For recording", "microphone"),
    C("audio.inputChannels", "Input channels", "1+2", {"1+2|Stereo: inputs 1 + 2", "1|Input 1 only", "2|Input 2 only"}, "A track can have its own: right-click its record button. One input = one microphone", "mono stereo left right"),
    C("audio.sampleRate", "Sample rate", "auto", {"auto|Follow device", "44100|44.1 kHz", "48000|48 kHz", "96000|96 kHz"}),
    C("audio.buffer", "Buffer", "auto", {"auto|Automatic", "32|32", "64|64", "128|128", "256|256", "512|512", "1024|1024", "2048|2048", "4096|4096", "8192|8192"}, "Samples. Smaller: lower latency. Larger: steadier in heavy songs. Automatic: 1024 for Bluetooth, 128 while you play or record"),
    C("audio.upsample", "Upsample to sound card", "off", {"off|Off", "2|2 × the rate", "4|4 × the rate", "8|8 × the rate", "max|Sound card's highest"}, "Higher sample rate to your DAC. 1.5 to 4 dB quieter, so peaks fit", "upsampling oversampling dac converter hi-res 192 384 khz delay"),
    C("audio.upsampleFilter", "Upsampling filter", "reference", {"reference|Reference: flat, safe choice", "apodizing|Apodizing: softens converter ringing", "intermediate|Intermediate phase: little pre-ringing", "minimum|Minimum phase: no pre-ringing, punchy", "gentle|Gentle: short and soft"}, "Live playing: Gentle or Minimum phase add least delay", "upsampling dac ringing linear phase apodising"),
    A("audio.filterTest", "Compare two filters blind", "On your own song, equally loud. Tells you if you can hear it", "Open…", "abx upsampling filter listening test difference"),
    T("audio.evenKeys", "Even timing when playing", false, "Notes keep the exact spacing you played, but sound half a buffer later on average", "steady timing jitter latency delay live play keys pads soonest"),
    T("audio.lowMonitor", "Reduced latency when monitoring", true, "The track you play or sing on answers at once, without waiting for slower tracks. With the buffer on Automatic, the sound card takes 128 samples meanwhile", "low delay live play record dual path compensation"),
    T("audio.guard", "Output guard", true, "Mutes output on a very loud blast, a feedback howl or a stuck signal", "safety protect ears speakers feedback blast limiter"),
    C("audio.skipSlow", "Skip slow effects while you play", "off", {"off|Off", "3|Over 3 ms", "6|Over 6 ms", "12|Over 12 ms"}, "The track you play or sing on leaves them out, so you hear yourself sooner. Exports and other tracks keep them", "low latency monitoring record plugin delay compensation constrain bypass"),
    A("audio.refresh", "Look for devices again", "New sound cards show up by themselves. This looks again", "", "refresh find"),
    T("audio.checkDevice", "Check output device", true, "Tells you once when sound goes through Bluetooth, a program like eqMac or BlackHole, or a headset in call mode, and offers a better output"),
    A("audio.cards", "Several sound cards…", "Plays through more than one at once, in step", "Open…", "multiple outputs interfaces speakers sync together"),
    H("Recording input"),
    C("rec.early", "Keep sound before Record", "30", {"0|Off", "10|10 seconds", "30|30 seconds", "60|1 minute"}, "Armed audio tracks always keep their last seconds. After a recording, pull the clip's left edge to bring them in", "early pre record buffer retroactive missed take"),
    T("audio.hearInput", "Hear yourself", false, "Armed tracks play their input. Leave it off with direct monitoring; near speakers it can howl", "input monitoring microphone"),
    A("audio.testInput", "Test input", "Shows for 8 seconds how loud it is. Nothing is recorded"),
    H("Recording delay"),
    A("audio.measure", "Measure delay", "", "", "round trip latency loopback offset"),
    A("audio.useMeasured", "Use what was measured", "Sets recording delay below", "", "offset latency"),
    N("audio.recOffset", "Recording delay", 0, -500, 500, 0.1, " ms", "Moves recorded audio earlier by this much, on top of what the sound card reports"),
    A("audio.keyDelay", "Measure key to ear", "", "", "latency played note keyboard pad delay real microphone"),
    H("Listening and Recording"),
    C("audio.setup", "Setup in use", "listen", {"listen|Listening", "rec|Recording"}, "Each keeps its own output and input: choose them above while the setup is in use", "interface switch role"),
    C("audio.armSetup", "Switch to Recording when I arm", "audio", {"audio|An audio track (recommended)", "any|Any track, also instruments", "off|Never: I switch myself"}, "And back to Listening when no such track is armed any more", "automatic record enable"),
    I("audio.setupUses", "Other setup", "listening recording devices"),
    A("audio.setupAuto", "Fill Recording setup by itself again", "It takes a connected audio interface, and plays through it too"),
    H("Interface and DAC"),
    I("audio.deviceIs", "This sound card", "model rates bits channels dac converter interface"),
    C("audio.profile", "Device profile", "", {"|Automatic"}, "", "model dac interface scarlett zoom fiio topping chord rme motu"),
    C("audio.deviceMode", "Made for", "auto", {"auto|Automatic", "dac|DAC mode", "int|Interface mode"}, "", "listening recording converter interface"),
    A("audio.recommended", "Recommended settings", "", "", "buffer sample rate dac interface apply"),
    T("audio.keepRate", "Keep the sound card at the chosen sample rate", true, "", "switch follow khz dac"),
    S("audio.deviceVolume", "Sound card's own volume", -1, 0, 100, 1, " %", "", "dac link loud"),
    T("audio.volumeKeys", "Volume keys move Fortuan's level on Bluetooth", true, "On the Mac, with Fortuan in front: smooth, without gaps. Above 100 % it turns up the speaker itself. Needs the Accessibility permission. Stopped after an update? Take Fortuan off that list and allow it again", "keyboard speaker headphones stutter hiccup accessibility"),
    A("audio.volumeFull", "Its volume at 100 %", "Loud! Turn the amplifier or the knob on the sound card down first", "", "dac full level"),
    I("audio.bitCheck", "Is it bit-perfect now?", "dac lossless converted resampled"),
    H("Safe volume"),
    T("audio.fadeIn", "Fade in over 1.5 s for a new or returning device", true, "Instead of at once"),
    S("audio.newDeviceLevel", "A new device starts at", 20, 0, 100, 5, " %", "Fortuan's own level, until you press Normal level. 100 % is off"),
    A("audio.normalLevel", "Normal level", "Brings a device that started quietly up to the full level"),
    C("audio.unplug", "When listening device is unplugged", "hold", {"hold|Go on silently until it is back (recommended)", "ask|Stop and ask", "keep|Keep playing on default output", "wait|Stop and wait for it"}),
    H("Running now"),
    I("audio.nowDevice", "Plays through", "output device"),
    I("audio.path", "Signal path", "exclusive shared converted resampled format bits khz latency"),
    I("audio.nowRate", "Rate and buffer", "sample rate khz samples"),
    I("audio.nowDelay", "Delay to your ears", "latency ms"),
    I("audio.nowDrops", "Dropouts", "clicks gaps overload"),
    A("audio.restartEngine", "Restart audio engine", "When the sound stopped or crackles: the song stays open", "", "reset fix"),
    A("audio.panic", "Stop all sound", "Ends every note, tail and test tone at once", "", "panic hanging note silence"),
    H("Howl Guard"),
    A("audio.howlguard", "Howl guard", "For live inputs heard through speakers", "", "feedback microphone speakers"),
    T("audio.howlCut", "Let howl guard cut", false, "Off: it only watches and counts. Turn on when counts look good", "feedback watch only"),
    I("audio.howlCounts", "False alarms and misses", "howl guard counts per hour"),
    A("audio.howlWrong", "Last warning was wrong", "Counts a false alarm"),
    A("audio.howlMissed", "A howl was missed", "Counts a howl that got no warning"),
    A("audio.howlFreeze", "Freeze howl guard", "Hold current notch and pause changes"),
    A("audio.howlUndo", "Undo howl notch", "Remove current notch and freeze"),
    A("audio.howlLog", "Change log", "Frequency, input, time and reason"),
    H("Listening"),
    T("audio.swapLR", "Swap left and right channels", false),
    T("audio.monoCheck", "Mono check: hear mix in mono", false),
    T("audio.limiter", "Safety limiter on master", true, "Catches sudden loud peaks"),
    C("audio.ceiling", "Limiter holds peaks at", "-0.3", {"-0.3|−0.3 dBFS", "-1|−1 dBFS", "-3|−3 dBFS", "-6|−6 dBFS", "-10|−10 dBFS"}, "Lower protects ears and speakers more; exports are not changed", "safety ceiling volume loud"),
    S("audio.balance", "Balance", 0, -100, 100, 1, "", "Below 0 is left, above 0 is right; exports are not changed"),
    T("audio.dcBlock", "Remove DC offset", false, "Filters what is below hearing (4 Hz) before the sound card", "dc blocker rumble"),
    C("audio.headroom", "Internal headroom", "-6", {"0|0 dB (none)", "-3|−3 dB", "-6|−6 dB (as it comes)", "-12|−12 dB"}, "Room for loud peaks before the master. Changes how loud songs play and export", "gain level master"),
    T("audio.bitPerfect", "Bit-perfect", false, "For converters that set the volume themselves: no headroom, limiter, balance, mono, swap or DC filter. It plays louder, so turn the converter down first", "dac lossless hifi headphones"),
    H("Test tone"),
    A("audio.tone", "Test tone", "Checks the speakers, their sides and the level. It ends when this window closes", "", "speaker check sine noise"),
    C("audio.toneKind", "Kind", "sine", {"sine|Sine", "sweep|Sweep 20 Hz to 20 kHz", "pink|Pink noise", "white|White noise", "lr|Left, right, left…"}, "", "test tone"),
    N("audio.toneHz", "Pitch", 447, 20, 20000, 1, " Hz", "For sine and left, right"),
    S("audio.toneDb", "Level", -24, -60, 0, 1, " dB", "Test tone"),
  }});
  t.push_back({"plugins", "Plug-ins", {
    T("plugins.vst3", "Use VST3 plug-ins", true, "", "vst plugin format"),
    T("plugins.clap", "Use CLAP plug-ins", true, "", "clap plugin format"),
    T("plugins.lv2", "Use LV2 plug-ins", true, "", "lv2 plugin format linux"),
#ifdef __APPLE__
    T("plugins.au", "Use Audio Units", true, "", "au audio unit component plugin format"),
#endif
    T("plugins.scanAtStart", "Look for new plug-ins after each start", true, "Quietly, and only new and updated ones. Never while a song plays", "scan vst rescan plugin folder"),
    T("plugins.standby", "Keep a recording of plug-in tracks", true, "Made while nothing plays, and saved in the song. It plays where a plug-in is missing. Off: smaller song files", "missing plugin standby freeze render bounce another computer"),
    T("plugins.apart", "Keep plug-ins apart from Fortuan", true, "One that crashes stops alone and is loaded again. Off: a little less work for the processor. For plug-ins loaded from now on", "crash sandbox process separate bridge"),
    C("copies.size", "Copies that keep dials", "small", {"small|Small", "full|Full"}, "Freeze, Keep dials. Small keeps the sound of each dial's ends, Full of every step: about four times the space, a little closer", "freeze copy size megabytes changeable dials"),
    T("plugins.windowsFollow", "Open a plug-in's window with its track", true, "Its window opens by itself when its track is shown. One you closed stays closed", "vst window open automatically auto follow track"),
    T("plugins.everyFormat", "Show a plug-in once for each format", false, "Off: a plug-in in several formats shows once, VST3 first", "duplicate double vst au clap lv2"),
    T("audio.araClips", "ARA plug-ins edit audio clips", true, "Melodyne and other ARA plug-ins see the track's clips, play them and keep their edits in the song. Off: they work as plain effects", "melodyne ara pitch vocalign spectralayers"),
    T("plugins.onlineLogos", "Look online for makers' logos", true, "Gets a known maker's icon from its web site once, and newer plug-in lists from GitHub. Nothing about you is sent. Off: no site is visited", "logo picture image internet web online vst icon"),
    T("plugins.presets", "Show plug-ins' presets in browser", true, "Opens each plug-in that lists its presets once, out of sight. Never while a song plays", "preset vst list bank patch factory"),
    T("plugins.tidyPresets", "Tidy up names of plug-in presets", true, "BA_FAT_REESE_01 shows as Fat Reese 01. Only the look: the plug-in's own names stay, and a search finds both", "preset title name clean caps underscore rename"),
    A("plugins.list", "All plug-ins…", "Everything that was found, and the plug-ins of this song", "", "vst vst3 list scan"),
  }});
  t.push_back({"midi", "Record and MIDI", {
    H("Capture"),
    C("midi.capQuantize", "Quantize capture", "off", {"off|Off: keep my timing", "1/16|1/16 notes", "1/8|1/8 notes", "1/4|1/4 notes"}, "Capture: moves the captured notes onto the grid"),
    C("midi.capPlace", "Place a capture", "played", {"played|Where I played it", "playhead|At playhead"}),
    C("midi.capTempo", "Capture, song stopped", "find", {"find|Find my tempo", "song|Keep song's tempo"},
      "Find my tempo: notes played while the song stands still land on your beat. Songs without clips take your tempo, others keep their own"),
    C("midi.capPhrases", "Capture finds phrases", "auto", {"auto|Where I paused", "gap|After a set silence"},
      "Where I paused: a phrase ends at a pause longer than your playing, about a bar. A set silence: the time below"),
    N("midi.capGap", "Capture: a phrase ends after a silence of", 10, 2, 60, 1, " s"),
    N("midi.capLookBack", "Capture: look back at most", 5, 1, 30, 1, " min"),
    N("midi.capLength", "Capture window keeps", 60, 30, 300, 30, " s"),
    H("Controllers"),
    T("midi.push1", "Use a Push 1 when it is connected", true, "", "ableton controller"),
    T("midi.pushWindow", "Push window opens when a Push is switched on", true, "", "ableton controller show"),
    T("push.lead", "Shapeshift: Fortuan leads", false, "Off: Fortuan follows your speed", "live stage push follow lead tempo"),
    T("push.speedAtBar", "Shapeshift: new speed at next bar", false, "Off: song slows or speeds up at once", "live stage push tempo slow follow bar"),
    C("midi.padBrightness", "Push pads brightness", "high", {"low|Low", "medium|Medium", "high|High"},
      "Played pads and Chord Match shades keep their own brightness"),
    C("midi.pushHold", "Push hold time (Repeat, Scales, Quantize)", "180", {"100|100 ms", "140|140 ms", "180|180 ms", "250|250 ms", "350|350 ms"},
      "Shorter than this is a tap; longer shows the button's settings"),
    A("ctl.mappings", "Controllers and MIDI mappings…", "Turn devices on or off, see what MIDI learn bound"),
    A("view.push", "Push window…", "What the Push 1 shows, and click its pads and buttons"),
  }});
  t.push_back({"mixer", "Mixer", {
    H("Meters and sends"),
    T("mixer.levelWells", "Level meters view", false),
    C("mixer.meterBallistics", "Level speed", "fast", {"fast|At once", "normal|Normal", "slow|Slow"}, "How fast the levels fall when the sound does", "speed of the levels meter speed fall-back ballistics slow fast"),
    T("mixer.peakHold", "Hold peaks", true),
    T("mixer.calmMeters", "Calm meters", false, "Levels stay grey until they are close to full: colour only where a channel needs a look", "dark cockpit quiet grey colour only problem"),
    C("mixer.buttonColours", "Mixer button colours", "red", {"red|Red when hot", "yellow|Yellow and red", "green|Green, yellow and red", "heat|Heat"}, "What the Mixer button in the transport bar shows by colour. Red: over 0 dB, and it fades in 2 seconds. Yellow: from -6 dB", "transport bar level clip clipping hot warning skyline"),
    C("mixer.sendMode", "New sends are", "post", {"pre|Pre-fader", "post|Post-fader"}),
  }});
  t.push_back({"arrange", "Arrange", {
    H("Grid"),
    C("arrange.snap", "Snap", "auto", {"auto|Smart: follows the zoom and what is there"}, "Same as the Grid button over the tracks"),
    H("Loop"),
    C("arrange.loopAt", "Loop button and key", "playhead", {"playhead|Best bars at playhead", "last|Last loop again"}, "Best bars: takes the bars around the playhead that go round without a gap", "smart loop cycle seamless perfect automatic"),
    C("arrange.loopLength", "Smart loop length", "0", {"0|Best fit", "1|1 bar", "2|2 bars", "4|4 bars", "8|8 bars", "16|16 bars"}, "Best fit: 1 to 8 bars, whichever goes round best", "loop bars automatic"),
    C("arrange.loopStart", "Smart loop starts", "wait", {"wait|At right moment", "now|At once"}, "Right moment: plays on and goes round on a bar line. At once: the bars you just heard", "loop sync wait instant"),
    C("arrange.loopColor", "Loop colour", "yellow", {"yellow|Yellow", "grey|Light grey", "blue|Bright blue"}, "The loop in the ruler, its lines, its button, and the playhead inside it", "loop cycle color yellow blue grey gray"),
    H("Following playhead"),
    T("arrange.follow", "Follow playhead", true),
    T("arrange.followResume", "Follow again 3 s after you scroll", true),
    C("arrange.followMode", "How it follows", "page", {"center|Keep centred", "stay|Stay in place", "lead|Look ahead", "page|Page by page", "edge|Push at edge"}, "Also on a right-click on playhead"),
    H("Live"),
    T("live.zoom", "Zoom to playing part", false, "With Live on, the view goes to the playing part, and back afterwards. Off: the view stays", "live part zoom follow stage"),
    T("live.lowLatency", "Low latency while Live is on", true, "Low latency mode goes on and off with Live", "live delay perform stage"),
    T("live.clipDials", "Clip dials", true, "Four dials beside each track's Hold, for the clip that plays. Right-click one to choose its knob", "live performance knobs macro envelopes"),
    T("room.on", "Room correction", false, "Only what you hear, never an export. Measure the room first", "live venue acoustics speakers microphone equalizer"),
    A("room.correct", "Measure room…", "With a microphone where you listen", "Open…", "room correction venue acoustics calibrate"),
    T("head.on", "Headphone correction", false, "Only what you hear, never an export", "headphones earphones equalizer by ear"),
    T("head.cross", "Crossfeed", false, "Headphones: a little of each side in the other ear, as with speakers. Never in an export", "headphones bauer bs2b stereo width speakers ears"),
    A("head.correct", "Set up headphones…", "Your model's curve, then match by ear", "Open…", "headphone correction calibrate"),
    H("How Live shows"),
    C("live.edge", "Window edge", "bar", {"bar|Bar on top", "low|Bar below", "runs|Runs with part", "line|Thin line", "corners|Corners", "top|Line on top", "none|None"}, "Red sign that Live is on. Bar: fills once for each part, a mark at each bar. In a window, a frame too", "live sign indicator red border frame"),
    T("live.edgeThick", "Thick edge", false, "", "live sign border wide tick"),
    T("live.beat", "Beat lamps", true, "A lamp for each beat, beside Live sign", "live beat count metronome lights visual"),
    T("live.black", "Stage colours", true, "Colours below while Live is on. Your theme comes back afterwards", "live dark stage theme look"),
    C("live.light", "Dark or light", "dark", {"dark|Dark", "light|Light", "amber|Amber"}, "Light: for daylight. Amber: warm, for late nights", "live day sun outside bright mode night warm"),
    C("live.ground", "How dark", "same", {"same|As your theme", "black|Black", "near|Near black", "grey|Dark grey"}, "Ground of dark mode", "live background black grey"),
    T("live.countdown", "Large countdown", true, "Bars until next part, at top left", "live count bars next number"),
    T("live.partSigns", "Part signs", true, "Waiting part counts down and blinks, others step back", "live waiting next blink part"),
    T("live.clips", "Clear song", true, "Pure colours, bar lines only, playing bar marked, silent clips back", "live clips grid muted colours"),
    T("live.tracks", "Stage tracks", true, "Name, large M and S, level. Recording and too loud show in red", "live track header mute solo meter clip"),
    T("live.lines", "Clear automation", true, "Thick lines with dots and value now", "live automation line value"),
    T("live.dials", "Bold dials", true, "Thicker dials and large numbers in Stage window", "live macro knob stage"),
    T("live.warn", "Large warnings", true, "Trouble shows large, in middle", "live error warning notice alert"),
    T("live.bigParts", "Larger parts", true, "Parts over tracks are larger", "live big buttons size"),
    T("live.stepBack", "Building tools step back", false, "Editing buttons are fainter while Live is on. They come back under the pointer", "live dim quiet tools"),
    H("Before going live"),
    T("live.readyCheck", "Ready check at Live button", true, "Sound card, late buffers, controllers, samples and power, then Go live", "live perform stage check show"),
    // the playhead (Ilja's pick of 23 Dec 2026): Settings > Arrange > Playhead shows these beside a small playhead that
    // does what they say (frame/settings_playhead.cpp); arrange/playhead.h says what each one draws
    H("Playhead marker"),
    C("arrange.phHead", "Marker in ruler", "shield", {"shield|Clear shield", "outline|Outline", "tint|Tinted", "slim|Slim", "flag|Flag", "none|None"},
      "The clear shield lets the ruler's numbers through. The flag says where the playhead is", "playhead head triangle shield flag marker"),
    C("arrange.phFlag", "Flag says", "bar", {"bar|Bar and beat", "time|Time", "both|Bar and time", "part|Part of song", "tempo|Tempo", "left|Bars to go"},
      "Counts down to the loop's end or the next song part", "playhead flag information"),
    C("arrange.phColor", "Playhead colour", "white", {"white|White", "green|Green", "blue|Blue", "yellow|Yellow", "orange|Orange", "red|Red", "pink|Pink", "violet|Violet"},
      "Also on a right-click on playhead"),
    H("Playhead line"),
    C("arrange.phStyle", "Playhead line", "logic", {"logic|Hairline", "hair|Bold"}, "", "playhead look"),
    C("arrange.phWidth", "Playhead thickness", "1", {"1|Hairline", "2|2 points", "3|3 points", "4|4 points"}),
    T("arrange.phClipColor", "The line takes a tint of the clip it crosses", true, "A light tint of each clip's colour, only on that clip", "playhead clip colour"),
    T("arrange.phContrast", "Line stays visible on every colour", true, "Slightly darker on light parts, lighter on dark ones, only where needed", "playhead contrast black white visible"),
    T("arrange.phLevels", "Level ticks on line", true, "A small tick for every track that sounds", "playhead level meter"),
    T("arrange.phWash", "Veil over what has played", true, "A faint veil from where Play began to the playhead", "playhead played wash"),
    H("Playhead shows"),
    T("arrange.phPlayLook", "Stopped or playing", true, "Quieter while the song stands, full while it plays", "playhead state"),
    T("arrange.phRecLook", "Recording", true, "Red while a take runs, with a red strip in the ruler over it", "playhead record red"),
    T("arrange.phLoopLook", "Loop", true, "Takes the loop's colour inside it. The marker shows at the loop's start just before the jump back", "playhead loop cycle ghost"),
    T("arrange.phStartMark", "Start mark", true, "A small mark where Play starts from", "playhead start position return"),
    T("arrange.phCountIn", "Count-in on playhead", true, "A numbered block for each count-in beat; the line is dashed until the song starts", "playhead pre-roll"),
    T("arrange.phOffscreen", "Pointer when it is out of sight", true, "At the ruler's edge: which way and how far. A click shows the playhead", "playhead off-screen"),
    H("Playhead and mouse"),
    T("arrange.phReadout", "Read-out while dragging", true, "Bar and time over the marker while you drag it", "playhead drag position"),
    T("arrange.phSkim", "Faint line under pointer", true, "In the ruler: where a click would put the playhead", "playhead skimmer hover"),
    T("arrange.phActions", "Quick actions on marker", true, "Rest on the marker: split, new song part, loop start and end. Right-click the playhead for their names", "playhead split loop menu"),
    T("arrange.phStreak", "Streak after a jump", true, "A short streak from the old place to the new one", "playhead jump locate"),
    H("Transport bar"),
    C("arrange.loopShows", "Loop shows", "song", {"song|Whole song, loop lit in it", "boxes|One box per end"}, "Right-click loop box changes it too", "transport bar locator start end song part"),
    C("arrange.barShows", "Bar counter shows", "part", {"all|Bar, beat, sixteenth, ticks", "beat|Bar and beat", "part|Bar, beat and song part", "lights|Bar and beat lights", "inpart|Bar inside song part"}, "Right-click bar counter changes it too", "transport bar position section"),
    C("arrange.timeShows", "Time shows", "song", {"played|Time played", "left|Time left", "both|Played and left", "next|Next song part", "song|Place in song"}, "Right-click time changes it too", "transport bar clock remaining section"),
    C("arrange.tempoShows", "Tempo box shows", "number", {"number|Tempo", "lights|Tempo and beat lights"}, "Right-click tempo changes it too", "transport bar bpm beat"),
    C("arrange.loudShows", "LUFS shows", "target", {"number|Number", "target|Number and target", "history|Number and last seconds"}, "Right-click LUFS changes it too", "transport bar loudness target"),
    H("Time clock"),
    C("arrange.clock", "Time clock shows", "hms", {"hms|Hours, minutes, seconds.milliseconds", "ms|Minutes and seconds.milliseconds", "tc|Timecode, 30 frames a second"}, "Right-click clock changes it too", "timecode smpte"),
  }});
  t.push_back({"project", "Project", {
    H("Current project"),
    A("project.save", "Save", "", "Save"),
    A("project.saveAs", "Save as…", "Choose a folder and a name for the song", "Save as…"),
    A("project.open", "Open…", "Another .421 song, in its own tab"),
    A("project.saveTemplate", "Save as template…", "Keep this setup to start new projects from", "Save…"),
    A("project.saveCopy", "Save a copy…", "A separate .421; you keep working on this song", "Save…"),
    A("project.openBackup", "Open a backup…", "An earlier save of this song, opened as a new tab"),
    A("project.songInfo", "Song info…", "Title, artist, key, tags, notes and cover, saved in the song"),
    A("project.checkFile", "Check file…", "Reads every part of the song file and checks it", "Check"),
    A("project.checkSound", "Check sound", "Compares the song with how it sounded when saved", "Check", "seal fingerprint same null test"),
    T("project.seal", "Sound seal", true, "Each save keeps a fingerprint of every device. On another computer or version Fortuan says if the song sounds the same, or what differs", "fingerprint same computer version check null"),
    A("project.collectSamples", "Collect all samples", "Everything inside the song file, so it can be sent", "Collect"),
    A("project.missingSamples", "Find missing samples…", "Samples that were moved or are on another computer", "Find"),
    H("Autosave and backups"),
    T("project.autosave", "Save a copy by itself", true, "Each edit is kept at once, also while you play or record. A full copy follows beside the sound, or after a recording. Closing songs keeps unsaved work in any case", "autosave recover"),
    T("project.askSave", "Ask to save when closing", true, "Off: songs close at once and come back at the next start", "close quit question save popup"),
    A("project.openAutosave", "Unsaved songs…", "Songs closed without saving stay 30 days", "Show", "bring back recover lost restore"),
    N("project.autosaveMin", "Every", 2, 1, 30, 1, " min"),
    N("project.backups", "Keep backups", 10, 0, 100, 1, "", "Files from earlier saves, in a “song backups” folder beside the song"),
    T("project.saveFile", "Also save the song file itself every 10 minutes", false, "Off: autosave keeps changes aside, and only you save the song file"),
    T("project.backupsInApp", "Keep backups in app's folder", false, "Off: in a “song backups” folder next to the song"),
    X("project.backupCopy", "Backup copies to", "", "Each save is copied there too. Best on another drive"),
    A("project.backupCopyPick", "Second folder…", "", "Choose…", "backup copy external disk drive"),
    T("project.undoInFile", "Save undo history and Time Machine versions in the song file", true, "Undo and Redo work again after you reopen it"),
    C("project.undoKeep", "Undo steps kept in file", "40", {"20|20", "40|40", "80|80"}),
    T("project.pictures", "Save a picture of the song into the file", true, "For Finder and Explorer: title, BPM, key, length, tracks and cover. Updates when you save"),
    T("project.pngNext", "Also save the picture next to the song as a .png file", false),
    H("Cloud"),
    A("cloud.open", "Songs on all computers", "In a folder, Nextcloud or your own server. No account", "Cloud…", "sync dropbox icloud onedrive webdav nas"),
    T("cloud.onSave", "Send songs when you save", true, "Off: only with “Send to cloud now”"),
    H("Files"),
    X("project.folder", "Projects folder", "", "Where Save As starts for a new song"),
    H("Time Machine"),
    T("project.timeMachine", "Time Machine snapshots", true, "A version a few seconds after each change and at each save"),
    N("project.timeMachineKeep", "Versions kept of each song", 100, 5, 500, 5, ""),
  }});
  t.push_back({"export", "Export", {
    H("Preset"),
    C("export.preset", "Preset", "custom", {"custom|Your own choices", "streaming|Streaming: Spotify, YouTube (-14 LUFS)", "apple|Apple Music and podcasts (-16 LUFS)",
      "club|Club and festival (-9 LUFS)", "cd|CD master (16 bit, 44.1 kHz)", "archive|Archive (32-bit float, no processing)"}, "Sets rows below"),
    A("export.savePreset", "Save as a preset", "Keeps the export choices below under a name, on this computer", "Save"),
    A("export.deletePreset", "Delete picked preset", "Your own only", "Delete"),
    H("File"),
    C("export.format", "File format", "wav", {"wav|WAV", "flac|FLAC (smaller, lossless)", "mp3|MP3", "iamf|IAMF (stereo, 24-bit / 48 kHz)"}),
    C("export.bitDepth", "Bit depth", "24", {"16|16 bit (CD)", "24|24 bit (studio)", "32|32-bit float (no rounding)"}, "WAV and FLAC; FLAC goes up to 24 bit"),
    C("export.flac", "FLAC compression", "best", {"best|Best (smaller file)", "fast|Fast"}, "Sound is identical either way", "size"),
    C("export.mp3", "MP3 quality", "320", {"320|320 kbit/s", "256|256 kbit/s", "192|192 kbit/s", "128|128 kbit/s"}),
    C("export.rate", "Sample rate", "project", {"project|Same as engine (48 kHz)", "44100|44.1 kHz", "48000|48 kHz", "88200|88.2 kHz", "96000|96 kHz",
      "176400|176.4 kHz", "192000|192 kHz"}, "MP3: 44.1 or 48 kHz"),
    H("What to export"),
    C("export.range", "Range", "song", {"song|Whole song", "loop|Loop", "playhead|From playhead to end"}),
    C("export.tail", "Tail (reverb and delay ring-out)", "2", {"0|None", "1|1 s", "2|2 s", "4|4 s", "8|8 s"}),
    H("Loudness"),
    C("export.loudness", "Loudness target", "off", {"off|Off (keep levels as mixed)", "-16|-16 LUFS (Apple Music, podcasts)", "-14|-14 LUFS (Spotify, YouTube)",
      "-11|-11 LUFS (loud streaming)", "-9|-9 LUFS (club, festival)", "-7|-7 LUFS (very loud)"}),
    C("export.normalize", "Normalize", "off", {"off|Off (keep levels as mixed)", "-1|Peak to -1.0 dBFS", "-0.1|Peak to -0.1 dBFS"}, "Used when loudness target is off"),
    T("export.truePeak", "Safety limiter on export", true, "True peak: catches peaks above ceiling"),
    C("export.ceiling", "True-peak ceiling", "-1", {"-1|-1.0 dBTP", "-1.5|-1.5 dBTP", "-2|-2.0 dBTP", "-0.5|-0.5 dBTP"}),
    C("export.dither", "Dither", "tpdf", {"tpdf|TPDF (recommended)", "shaped|Noise shaping, gentle", "strong|Noise shaping, strong", "off|Off"}, "When bit depth goes down. Shaping: for final 16-bit files"),
    H("High-quality render"),
    C("export.render", "Render quality", "1", {"1|Off", "clean|Clean devices", "2|Whole song at 2×", "4|Whole song at 4×", "8|Whole song at 8×"},
      "Clean devices: same mix, less aliasing. Whole song: some sounds change", "high-quality oversampling oversample hq upsampling"),
    C("export.filter", "Render filter", "reference", {"reference|Reference: flat, safe choice", "extreme|Extreme: up to a million taps, slow", "apodizing|Apodizing: softens converter ringing",
      "intermediate|Intermediate phase: little pre-ringing", "minimum|Minimum phase: no pre-ringing, punchy", "gentle|Gentle: short and soft"}, "Brings whole-song render back to file's rate", "downsampling algorithm linear minimum phase"),
    H("The same file every time"),
    T("export.seedOn", "Fixed seed", true, "Reverbs and dither use random numbers. On: the same song always gives the same file. Off: files differ slightly", "random same sound render bounce"),
    A("export.seed", "Seed", "", "New seed", "random reverb dither"),
    H("Extra files and name"),
    T("export.report", "Write a loudness report beside file", true),
    T("export.midi", "Also write the song's notes as a MIDI file", false),
    T("export.stems", "Also export stems (one file per track)", false),
    T("export.stemsByGroup", "Stems by group: a group and its tracks in one file", false),
    C("export.returns", "Returns", "each", {"each|In each stem", "separate|Separate stems", "both|Both"}, "Reverb and delay sends, in stems"),
    X("export.fileName", "File name", "{song}", "{song} = the song's name, {date} = today"),
    A("file.export", "Export mix", "Shows wave while it renders", "Export…"),
    A("file.exportStemsOnly", "Export stems (one file per track)", "Named after tracks, in a folder", "Export…"),
    H("Upsample and add detail"),
    A("file.improve", "Upsample file", "WAV, FLAC or MP3. Makes a new file beside it", "Choose…", "upsample resample detail clarity sharpen enhance"),
    C("improve.rate", "New sample rate", "x2", {"x2|Twice file's rate", "x4|Four times", "keep|Same rate", "88200|88.2 kHz", "96000|96 kHz",
      "176400|176.4 kHz", "192000|192 kHz", "352800|352.8 kHz", "384000|384 kHz"}),
    C("improve.filter", "Upsampling filter", "reference", {"reference|Reference: flat, safe choice", "extreme|Extreme: up to a million taps, slow", "apodizing|Apodizing: softens converter ringing",
      "intermediate|Intermediate phase: little pre-ringing", "minimum|Minimum phase: no pre-ringing, punchy", "gentle|Gentle: short and soft"}, "", "algorithm linear minimum phase apodizing sinc"),
    C("improve.detail", "Added detail", "off", {"off|None", "polish|Subtle polish", "mp3|Restore MP3 highs", "crisp|Crisp", "inner|Inner detail",
      "glass|Glass skeleton (wild)", "overgrown|Overgrown (wild)", "custom|My own sliders"}, "Sets sliders below"),
    S("improve.clarity", "Clarity", 0, 0, 300, 5, " %", "Tones stand out. Above 100 %: sound design"),
    S("improve.sharpen", "Sharpen", 0, 0, 300, 5, " %", "Sharper hits and attacks"),
    S("improve.air", "New highs", 0, 0, 300, 5, " %", "New treble above file's top. Pick a higher rate"),
    S("improve.texture", "Inner detail", 0, 0, 300, 5, " %", "Brings up tails, breaths and rooms"),
    S("improve.warmth", "Warmth", 0, 0, 300, 5, " %", "Gentle even harmonics"),
    S("improve.crunch", "Crunch", 0, 0, 300, 5, " %", "New grain above notes"),
    C("improve.bits", "Bit depth of new file", "24", {"16|16 bit", "24|24 bit", "32|32-bit float"}),
    C("improve.format", "Format of new file", "wav", {"wav|WAV", "flac|FLAC (up to 192 kHz)"}),
  }});
  t.push_back({"performance", "Performance", {
    H("Speed and battery"),  // core/energy.h, docs/native-ui/energy-saver.md
    C("energy.mode", "Energy saver", "off", {"off|Off", "auto|Auto", "on|On"}, "Auto: on battery, or with the computer's low power mode. Sound, timing, recording and export never change",
      "battery laptop power eco low power mode plugged in saving"),
    I("energy.now", "Right now", "battery saving plugged in percent"),
    H("Details"),  // folded on the page (settings_visual.cpp)
    T("energy.frames", "Fewer frames", true, "30 a second, 60 while you use mouse or keys. The playhead stays smooth", "fps battery"),
    T("energy.meters", "Slower meters", true, "Levels and moving pictures 15 a second", "battery"),
    T("energy.look", "Lighter look", true, "No blurred glass, no soft shadows", "battery blur frost"),
    T("energy.motion", "Less motion", true, "Small moves that only decorate stand still", "battery animations"),
    T("energy.engineRest", "Engine rests when stopped", true, "Sound engine sleeps while nothing plays", "battery"),
    T("energy.jobs", "Jobs wait for power", true, "Background work nobody asked for waits until plugged in", "battery freeze"),
    T("energy.lowBattery", "Stronger under 20 %", true, "On battery: always 30 frames, meters 10 a second, lightest look. Warns at 10 % and saves a copy", "low battery warning copy backup"),
    T("energy.sign", "Sign in top bar", true, "A leaf while it saves; a click pauses it", "battery leaf icon"),
    H("Drawing"),
    S("performance.speed", "Quiet to Fast", 2, 0, 2, 1, "", "Quiet: slow pictures, cool computer. Fast: as your screen can. Sound never changes", "fps frames battery fan old computer"),
    T("performance.more", "More", false, "Every small setting of this page", "advanced frames fps"),
    C("performance.frameLimit", "Frame limit", "display", {"display|As fast as screen", "none|No limit", "240|240 a second", "120|120 a second", "60|60 a second (saves battery)", "30|30 a second"}),
    C("performance.mixerRate", "Mixer motion", "display", {"display|As fast as screen", "240|240 a second", "120|120 a second", "60|60 a second", "30|30 a second"},
      "How often the Mixer's levels and pictures move. The sound is still measured 60 times a second", "mixer levels and pictures speed of the levels level speed meter updates smooth mixer frame rate fps scopes"),
    T("performance.hud", "Frame-rate read-out on screen", false, "Drag it anywhere; double-click switches simple and full", "fps counter hud"),
    C("performance.hudStyle", "Read-out shows", "full", {"simple|Only frame rate", "full|Everything: frame time, UI ms, GPU ms, graph"}, "", "fps counter simple"),
    T("performance.halfRes", "Half resolution on a Retina Mac", false, "4 times fewer pixels; from the next start"),
    T("performance.lightest", "Lightest look", false, "No lights, paper texture or animations; meters 15 a second", "extra light old computer"),
    T("performance.backgroundRest", "Rest when another app is in front", false, "Meters and pictures 8 a second; the sound is not touched. Energy saver always does this"),
    H("Sound engine"),
    C("audio.threads", "Processing threads", "0", {"0|Automatic (recommended)", "1|1", "2|2", "3|3", "4|4", "6|6", "8|8", "10|10", "12|12"}, "How many processor cores may work on the song at once. The sound is the same with any number", "cpu cores multicore performance worker"),
    T("performance.foresight", "Look ahead", true, "While nothing plays, finds where song clips, how loud it is and which bars are too heavy. Not with plug-ins in song", "foresight predict clipping loudness overload cpu before play background"),
    T("performance.freeze", "Freeze heavy tracks in background", false, "Tracks nobody edits play from a recording made while nothing plays", "cpu processor load automatic freeze track render cache"),
    H("Measure"),
    A("view.performance", "Performance report…", "CPU of both engines, heaviest tracks, dropouts, Copy report"),
    A("help.benchmark", "Performance test…", "A scripted run with a per-step report", "", "benchmark fps cpu gpu speed"),
    A("help.benchmarkLight", "Performance test, light only…", "Quick one", "", "benchmark fps cpu gpu speed"),
  }});
  if (const char* on = std::getenv("FORTUAN_SYSTEM"); on && *on)
    t.back().rows.push_back(A("help.heatTest", "Heat test, 4 minutes…", "Silent. Which chip gets hot, and how loud the fans have to be", "", "fans hot watts benchmark temperature"));
  // task VMN: Ilja's Chord sets page (14 Dec 2026). The sets themselves are drawn under these rows by midiwin (settingsExtra)
  // drawn by account/page.cpp: who is signed in, or the way in
  t.push_back({"account", "Account", {}});
  t.push_back({"chords", "Chord sets", {
    C("cmb.padPage", "Hold Note on Push shows", "groups", {"groups|Groups", "grid|Everything at once"},
      "Groups: one pad row of groups, with the open group's sets below", "push pads presets chord match"),
    T("cmb.zones", "Push pads in three zones", true, "Two rows of chords, a row that changes the held chord, and a melody below that always fits. Off: as many chord rows as the set has", "push pads chord match layout melody tools hold strum"),
    T("cmb.hint", "Show which chords fit next", true, "Lights the pads of chords that follow well", "hints chord match"),
  }});
  // Fortuan OS only (os/input.h, docs/native-ui/own-system-settings.md): what a computer's own settings are elsewhere
  if (const char* on = std::getenv("FORTUAN_SYSTEM"); on && *on) t.push_back({"system", "System", {
    H("Trackpad"),
    S("sys.padSpeed", "Speed", 50, 0, 100, 1, "", "How far pointer goes", "trackpad pointer mouse sensitivity tracking"),
    T("sys.padAccel", "Acceleration", true, "Further when your finger is quick", "trackpad pointer"),
    T("sys.tap", "Tap to click", true, "", "trackpad"),
    T("sys.taps", "Trackpad taps back", true, "You feel each click of a MacBook's own trackpad", "haptic feedback force touch vibrate click"),
    C("sys.press", "Click needs", "medium", {"soft|Soft press", "medium|Medium press", "hard|Hard press"}, "How hard you press for a click", "trackpad force pressure firm light"),
    C("sys.feel", "Haptic feedback", "medium", {"soft|Soft", "medium|Medium", "hard|Hard"}, "How strongly you feel it", "trackpad haptic feedback strength loud click"),
    T("sys.grab", "Three fingers grab", false, "Moves windows, clips and text. Desktops then change with four fingers", "trackpad drag gesture"),
    T("sys.palm", "Rests while you type a name", true, "Not while keys play notes", "trackpad palm typing"),
    H("Mouse"),
    S("sys.mouseTrack", "Speed", 20, 0, 100, 1, "", "How far pointer goes", "mouse pointer sensitivity tracking"),
    T("sys.mouseAccel", "Acceleration", true, "Further when your hand is quick", "mouse pointer"),
    T("sys.mouseNatural", "Wheel moves page", false, "Off: wheel moves view", "natural scroll direction reverse"),
    H("Scrolling"),
    S("sys.scrollSpeed", "Speed", 50, 0, 100, 1, "", "Two fingers on trackpad", "scroll trackpad"),
    T("sys.padNatural", "Page follows your fingers", true, "", "natural scroll direction reverse"),
    T("sys.glide", "Glide after a flick", true, "Lists and song, never dials", "scroll momentum inertia"),
    H("Pointer on screen"),
    C("sys.look", "Look", "7", numbered("System", pointerLooks()), "Block is made to be seen", "cursor pointer mac windows style theme visible"),
    C("sys.lookColour", "Colour", "0", numbered("As drawn", pointerColours()), "", "cursor pointer color"),
    C("sys.lookEdge", "Edge", "0", {"0|As drawn", "1|Thin", "2|Thick", "3|Double"}, "Double is seen on any ground", "cursor pointer outline contrast"),
    C("sys.pointer", "Size", "100", {"100|Normal", "150|Large", "200|Larger", "300|Largest"}, "", "cursor pointer big accessibility"),
    C("sys.lookSee", "Around it", "0", {"0|Nothing", "2|Ring"}, "", "cursor pointer visible accessibility"),
    H("Find and hide"),
    C("sys.find", "Find it", "spot", {"off|Off", "big|Shake: big", "spot|Shake: spotlight", "ctrl|Control twice"}, "Shake quickly from side to side. Control twice: spotlight, and shaking still makes it big", "cursor pointer lost locate"),
    C("sys.hide", "Hides", "typing", {"never|Never", "typing|While you type", "live|Also in Live, after 3 seconds"}, "Comes back when you move it", "cursor pointer stage"),
    H("Kind of acceleration"),
    C("sys.accelKind", "Kind", "mac", {"mac|Mac", "linux|Linux", "soft|Soft start", "two|Two speeds", "fine|Fine", "own|Own"}, "", "acceleration curve"),
    C("sys.accelLive", "While Live is on", "two", {"same|The same", "mac|Mac", "linux|Linux", "soft|Soft start", "two|Two speeds", "fine|Fine", "own|Own"}, "Two speeds: exact when slow, across the screen when quick", "acceleration curve stage"),
    H("Keys"),
    C("sys.layout", "Keyboard", "us", {"us|English"}, "Which letters its keys have", "layout language azerty qwerty qwertz"),
    S("sys.repeatWait", "Repeats after", 400, 150, 1000, 10, " ms", "How long a key is held", "key repeat delay"),
    S("sys.repeatRate", "Repeats", 30, 5, 60, 1, " a second", "", "key repeat rate"),
    T("sys.accents", "Hold a letter for é è ë", true, "Only while you type text", "accents umlaut special letters"),
    H("Double letters"),
    T("sys.fix", "Stop double letters", false, "For worn or dirty keys: the same key again, sooner than a finger can, does not count", "butterfly keyboard chatter bounce dust"),
    S("sys.fixMs", "Sooner than", 40, 15, 90, 1, " ms", "Higher stops more. Too high eats real double letters", "butterfly keyboard chatter"),
    I("sys.doubled", "Doubled so far", "butterfly keyboard chatter"),
    A("sys.forget", "Count again from zero", "After cleaning keys", "Reset"),
    H("Windows"),
    C("sys.windowButtons", "Buttons", "left", {"left|Left", "right|Right"}, "Close, put away and full screen, on windows beside Fortuan. Counts when web opens next", "close minimize maximize red yellow green traffic lights web browser"),
    H("Wireless"),
    T("sys.wifiStart", "Wi-Fi from start", false, "Known networks connect by themselves. Off: once you switch it on", "wifi network internet bluetooth headphones"),
    H("Fans"),
    C("sys.fans", "Fans", "normal", {"quiet|Quiet", "normal|Normal", "high|High"}, "Quiet slows the computer a little. Live turns them up beforehand", "heat noise cooling"),
    H("Battery"),
    T("sys.batteryCare", "Battery care", false, "Charges to 80 % only: for a computer that is mostly plugged in", "battery health limit charge 80"),
    T("sys.topBattery", "Show in top bar", true, "", "battery percent time left"),
    H("Clock"),
    T("sys.topClock", "Show in top bar", true, "", "time clock"),
    S("sys.setMinutes", "Set length", 0, 0, 240, 5, " min", "While Live is on, top bar counts against it. 0: only counts", "timer concert stage time"),
    C("sys.zone", "Time zone", "Europe/Brussels", {"Europe/Brussels|Brussels"}, "", "time clock city"),
    H("Locked screen"),
    A("sys.lock", "Lock now", "Song plays on. It never locks by itself", "Lock"),
    C("sys.lockKind", "Opens with", "words", {"words|A password", "numbers|Numbers"}, "Counts for your next new password", "pin password lock"),
    A("sys.lockNew", "New password", "", "Choose…"),
    A("sys.lockForget", "No password", "", "Take away"),
    H("Start again"),
    A("sys.first", "Set up this computer", "Keyboard, time zone, Wi-Fi, pointer", "Open"),
    A("sys.fresh", "Start fresh", "Every setting as it came. Songs, sounds and plug-ins stay", "Start…"),
  }});
  t.push_back({"developer", "Developer", {
    H("Labs"),
    A("dev.picks", "Picks…", "Everything waiting for your pick, on one page", "Open"),
    A("dev.soundLab", "Sound Lab…", "Pick sounds, straight through your sound card", "Open"),
    A("dev.sdk", "Desktop SDK…", "Pick how Fortuan looks and works", "Open"),
    A("view.scaleLab", "Scaling Lab…", "A ruler for this screen, and picks of how sharp Fortuan is drawn", "Open"),
    A("view.nameLab", "Artist Name Lab…", "Find a stage name", "Open"),
    H("Workshop"),
    A("view.workshop", "Workshop: every setting by its id…", "Also the ones without a control here"),
    A("song.rebuild", "Rebuild Song from Audio…", "A WAV becomes tracks, sections and notes that add up to it exactly", "Choose…"),
    A("song.rebuildSwap", "Swap Drum Kit", "In a rebuilt song: hear drums from the kit or as split", "Swap"),
    H("Help and repair"),
    T("developer.useLog", "Record what I do", false, "Every press, key and edit, to find bugs. Stays on this computer, 40 MB at most. No typed text, no names", "log recorder history trace privacy"),
    T("developer.teach", "Teach mode", false, "For a friend trying tutorials: mark what you like, say a step in your words. Nothing is sent", "tutorial friend test report lessons"),
    A("help.safeMode", "Restart in safe mode"),
    A("help.showFolder", "Show settings folder"),
  }});
  for (SettingTab& tab : t)  // Look > Theme > Glass windows: a switch for every window, all off as standard
    for (size_t i = 0; i < tab.rows.size(); ++i) {
      if (tab.rows[i].label != "Glass windows") continue;
      std::vector<SettingRow> rows;
      for (const ui::GlassGroup& g : ui::glassGroups())
        for (const ui::GlassWindow& w : g.windows)
          rows.push_back(T(std::string("glass.") + w.id, std::string("Glass: ") + w.name, false, "The song shows softly through this window. Many glass windows at once cost speed"));
      tab.rows.insert(tab.rows.begin() + i + 1, rows.begin(), rows.end());
      break;
    }
  addMoreSettings(t);  // task NGP: the rest of the page's rows (settings_more.cpp)
  // Live has its own page (Ilja's pick of 31 Dec 2026): its rows are written with the arrangement's and move here
  SettingTab live{"live", "Live", {}};
  for (SettingTab& tab : t) {
    if (tab.id != "arrange") continue;
    bool mine = false;
    std::vector<SettingRow> stay;
    for (SettingRow& r : tab.rows) {
      if (r.kind == SettingRow::Header) mine = r.label == "Live" || r.label == "How Live shows" || r.label == "Before going live";
      (mine ? live.rows : stay).push_back(std::move(r));
    }
    tab.rows = std::move(stay);
  }
  t.push_back(std::move(live));
  // The tabs in the order of the list (Ilja, 24 Dec 2026: rearranged so that things are found): how the app looks, the
  // song's two views, sound in and out, files, the machine. The blocks above stay where they are in this file.
  static const char* const order[] = {"general", "account", "system", "look", "layout", "keys", "arrange", "mixer", "audio", "midi", "chords", "plugins", "live", "project", "export", "performance", "developer"};
  auto place = [](const std::string& id) {
    int n = 0;
    for (const char* o : order) { if (id == o) return n; ++n; }
    return n;  // a tab nobody listed: after the others, in the order it was made
  };
  std::stable_sort(t.begin(), t.end(), [&](const SettingTab& a, const SettingTab& b) { return place(a.id) < place(b.id); });
  if (!liveParts)  // the row of the Live view is put away with it (core/live_parts.h)
    for (SettingTab& tab : t) std::erase_if(tab.rows, [](const SettingRow& r) { return r.id == "look.stageLive"; });
  return t;
}

}  // namespace

const std::vector<SettingTab>& settingsSchema() {
  static const std::vector<SettingTab> s = build();
  return s;
}

void defineSettings(Prefs& p) {
  for (auto& t : settingsSchema())
    for (auto& r : t.rows)
      if (hasValue(r)) p.define(r.id, r.def);
}

const SettingRow* findSetting(const std::string& id) {
  for (auto& t : settingsSchema())
    for (auto& r : t.rows) if (r.id == id) return &r;
  return nullptr;
}

}  // namespace fn::frame
