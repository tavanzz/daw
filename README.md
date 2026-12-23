# MICINSTATION

A cross-platform digital audio workstation written in C++20 with
[JUCE](https://juce.com). Up to v0.8.0-rc.4 it was called DAW, its working title: those
copies update themselves to MICINSTATION and keep their settings, and projects saved as
`.dawproject` still open.

Targets: Windows, macOS and Linux now; iOS/iPadOS and Android later.

> **Licensing.** MICINSTATION is not open source: its code is published to be read, and the
> released versions are free to install and use ([LICENSE.txt](LICENSE.txt)). It uses
> JUCE under the commercial [JUCE 9 licence](https://juce.com/legal/juce-9-licence/),
> Starter tier, free under US$20,000 of revenue in twelve months. See [Licence](#licence).

## Installing

Download the latest version from the
[releases page](https://github.com/tavanzz/daw/releases/latest):

- **macOS 12 or later** (Apple Silicon and Intel): `MICINSTATION-x.y.z-macOS.dmg`. Open
  it and drag MICINSTATION onto Applications. If macOS says it cannot check the app (a build without an
  Apple signature, as the release notes say), open System Settings > Privacy & Security
  and choose Open Anyway, once.
- **Windows 10 or 11** (64-bit): `MICINSTATION-x.y.z-Windows-x64-Setup.exe`. Choose "only for me"
  (no administrator rights) or "for all users". While the installer is not signed,
  SmartScreen warns: More info > Run anyway. With Smart App Control on, Windows refuses
  unsigned installers altogether.
- **Linux** (x86_64; Ubuntu 24.04, Debian 13, Fedora 40 or newer): the AppImage. Make it
  executable (`chmod +x MICINSTATION-*.AppImage`) and run it. Plugins in `~/.vst3`, `/usr/lib/vst3`
  and the LV2 folders are found as usual.

The first launch asks where to play (your audio interface), which theme you like, and
whether crash reports may be sent; nothing else. At every launch MICINSTATION checks GitHub for a
newer version (Help > Check for Updates at Launch switches it off) and offers it with its
release notes; Update Now downloads it, checks its signature and installs it. What it
sends and keeps: [docs/PRIVACY.md](docs/PRIVACY.md). Releasing: [docs/RELEASING.md](docs/RELEASING.md).

## Status

Phase 1 (v0.1.0): play a single WAV or AIFF file with transport controls, waveform
display and level meter.

Phase 2 (v0.2.0): multitrack and mixer. Tracks with clips on a timeline (move,
trim, delete; one load per file), a ruler in time and bars with grid and snap, zoom
and scroll, a loop region; a mixer with volume, pan, mute, solo and meters per track
and a master bus; WAV export through the same code as playback; undo/redo; project
format version 2.

Phase 3 (v0.3.0): audio recording. Inputs per track (mono or stereo),
arming and recording several tracks at once, input monitoring (off / auto / on) and
input meters, latency compensation with a loopback measurement, metronome and
count-in, punch in/out on the loop region, recovery of recordings interrupted by a
crash, and playback and recording streamed from disk. Project format version 3.

Phase 4 (v0.4.0): effects and automation. Insert chains on every track, aux bus
and the master (add, remove, reorder and bypass while playing, without clicks); aux
buses fed by pre- or post-fader sends; built-in equaliser, compressor, limiter,
tempo-synced delay and reverb; delay compensation that keeps every path aligned to
the sample; automation lanes for volume, pan, sends and every effect parameter;
effect editors with the equaliser's response curve and the compressor's gain
reduction; exports with the effects' tails. Project format version 4.

Phase 5 (v0.5.0): themes and animations. Three themes for the whole interface
(Neon Grid, Acid Terminal, Synth Chrome), switched live from View > Theme, with
bundled fonts and readable contrast checked by the tests; animations at three levels
with a switch per effect, following the system's "Reduce motion". The project
format does not change.

Phase 6 (v0.6.0): MIDI and instruments. MIDI tracks with MIDI clips; a piano roll
(draw, move, resize, delete, velocity, quantise with strength, transpose, previews)
with controller lanes for pitch bend, mod wheel, sustain, aftertouch and any CC; MIDI
input from every connected keyboard, monitored on armed tracks and recorded with the
count-in, punch and metronome; three built-in instruments (a polyphonic subtractive
synth with band-limited oscillators, a sampler and a sixteen-pad drum sampler) at the
start of the track's chain, so effects, sends, automation and delay compensation
apply; standard MIDI file import and export (type 0 and 1). Project format version 5.

Phase 7 (v0.7.0): external plugins. VST3 effects and instruments on every platform,
Audio Units (v2 and v3) on macOS and LV2 on Linux, hosted like the built-in ones
(chains, sends, bypass, delay compensation, automation, MIDI, undo, export, Panic);
scanning in a separate process that puts plugins that crash or hang on a list of
their own; a plugin browser with search, filters and favourites, dragged onto tracks
and mixer slots; each plugin's own editor in a window of its own (or a generic one);
plugin state saved in the project, kept intact when a plugin is missing. Project
format version 6.

Phase 8 (v0.8.0): distribution. Installers for macOS (a universal app, signed and
notarised when the Apple account is set up), Windows (per user or for everyone) and Linux
(an AppImage), built, checked and published by GitHub Actions from a tag; automatic
updates signed with Ed25519 and verified before installing; crash reports only with
consent, a local log, Help > About with every licence, and a first launch that asks only
for the audio output, the theme and the consent. The app took its name, MICINSTATION, before
v0.8.0 (it was DAW up to v0.8.0-rc.4: those copies update themselves to it).

Phase 9 (v0.9.0): co-op, first stage. Two or more people work on the same project from
different computers through a small server that one of them runs
([docs/SERVER.md](docs/SERVER.md): a rented server, one of you at home, or this Mac for
trying). Each copy plays its own audio; only edits, presence and audio files travel. A
track someone edits is theirs until they stop; everyone else sees their pointer,
selection and playhead in their colour; undo is personal; recordings and imports reach
the others in the background; Play for Everyone starts every copy at the same moment;
whoever drops out comes back by themselves. See [CLAUDE.md](CLAUDE.md#status) for the
steps.

Phase 10 (v0.10.0): work kept safe, clip editing and export. A recovery copy of unsaved
work offered after a crash, backups of earlier saves, splitting and copying clips and
notes, clip gain, fades and crossfades, FLAC and MP3 import, and export as WAV, FLAC or
MP3, mixed or as stems. Project format version 7; co-op protocol version 2, so everyone
in a session needs the same version and a co-op server must be updated too.

Phase 11 (v0.11.0): a browser of samples, kits and presets. Your own folders of audio
files, previewed and dragged in; presets of instruments, effects and plugins; a factory
drum kit synthesised by the project.

Phase 12 (v0.12.0): loop recording with takes. With Loop on, recording goes round the loop
and every pass is a take in one clip. Projects are format 8 and co-op speaks protocol 3:
everyone in a session needs the same version and the server must be updated too.

Phase 13 (v0.13.0): mixer groups and sidechain. Tracks can go into a group with its own
effects, fader, mute and solo; the compressor, and plugins that have a sidechain input,
can be keyed by another track. Projects are format 9 and co-op speaks protocol 4:
everyone in a session needs the same version and the server must be updated too.

Phase 14 (v0.14.0): automation recording and MIDI learn. With Write on Touch or Latch,
moving a control while the song plays records it as automation. The knobs and buttons of a
MIDI controller can be assigned to the mixer, to effect parameters and to the transport.
Projects and co-op are unchanged from 0.13.

Phase 15 (v0.15.0): time stretching. An audio clip can play slower or faster at the same
pitch, by dragging its end or fitted to the project's tempo. Projects are format 10 and
co-op speaks protocol 5: everyone in a session needs the same version and the server must
be updated too.

## Building

### Requirements

- CMake 3.25 or newer, Ninja, and a C++20 compiler.
- **macOS 12+**: Xcode or the Xcode Command Line Tools (`brew install cmake ninja`).
- **Windows 10+ (64-bit)**: Visual Studio 2022 with the C++ workload. Run the
  commands from a "x64 Native Tools Command Prompt" so that Ninja finds MSVC.
- **Linux** (tested on Ubuntu 24.04):

  ```bash
  sudo apt install build-essential cmake ninja-build pkg-config \
      libasound2-dev libcurl4-openssl-dev libfreetype-dev libfontconfig1-dev \
      libx11-dev libxcomposite-dev libxcursor-dev libxext-dev \
      libxinerama-dev libxrandr-dev libxrender-dev libxi-dev \
      xvfb
  ```

  `xvfb` is only needed to run the UI tests without a display:
  `xvfb-run -a ctest --preset debug`.

JUCE and Catch2 are downloaded automatically, at pinned versions verified by
SHA-256, the first time you configure.

### Build, test, run

```bash
cmake --preset debug
cmake --build --preset debug
ctest --preset debug
```

Use the `release` preset for an optimised build. On macOS, the `macos-universal`
preset builds a universal binary for Apple Silicon and Intel Macs.

The macOS app bundle ends up in `build/<preset>/app/daw_app_artefacts/<Config>/MICINSTATION.app`.

## Using the app

Add WAV, AIFF, FLAC or MP3 files with File > Import Audio (they land at the playhead, one new
track each) or by dragging them onto the tracks: one file dropped on a track goes onto
that track. Files are converted to the output device's sample rate when needed. An MP3 is
converted to a WAV in the project's `Audio` folder (a project never saved asks where to
go first).

- Drag a clip to move it (also onto another track), drag its left or right edge to
  trim it, click it to select it (Shift adds to the selection). Moves and edges snap
  to the grid unless Cmd is held. Where clips overlap, the one on top is heard.
- S splits the selected clips (or all under the playhead) there; Cmd+X, Cmd+C and Cmd+V
  cut, copy and paste clips at the playhead, and notes in the piano roll.
- A selected audio clip has a handle at each top corner to fade it in or out, and a tag
  at the bottom left to drag its level up or down (double-click: back to 0 dB). A fade
  over another clip of the track crossfades with it; Alt+Cmd+F crossfades the selected
  clips over their whole overlap.

Files and export:

- While there are unsaved changes a recovery copy is written every minute; after a crash
  the app offers it. Each save keeps what the file held before in `Backups/` next to it
  (the last 10).
- File > Export writes the mix (or the loop) as WAV, FLAC or MP3; "Stems" writes a file per
  track and bus instead, without the master's effects, all of one length, in a folder of
  their own.
- Click the ruler or an empty part of a track to move the playhead; drag across the
  ruler to set the loop region.
- Double-click the tempo or the time signature to change them; double-click a track
  name to rename it; right-click a track header to delete the track.
- In the mixer, double-click a fader or a pan knob to reset it.

Recording:

- Give a track an input with the button showing "In 1" (mono channels and stereo
  pairs of your interface), arm it with R, and press R (or the Rec button) to record
  every armed track from the playhead; press R, Space or Return to stop. Each take
  becomes a clip (one undo step) and a WAV file in the `Audio` folder next to the
  project, which is why a new project is saved first.
- The first time a track needs an input, macOS asks whether MICINSTATION may use the
  microphone. If you refuse, allow it later in System Settings > Privacy & Security
  > Microphone.
- Input monitoring per track: Auto plays the input while the track is armed and
  stopped and while it records; On always; Off never. Use headphones.
- Click (K) is the metronome, Count (Shift+K) counts in before recording (right-click
  for 2 bars), Punch (P) records only inside the loop region.
- File > Audio Settings chooses the input and output devices, the recording format
  (16-bit, 24-bit or 32-bit float WAV at the device's rate) and the latency offset.
  "Measure with a Cable..." measures your interface's round trip with a cable from
  an output to an input, so that recordings line up exactly with what you heard.
- Cmd+. discards the recording in progress (after asking). If the app quits during a
  recording, opening the project again offers to recover it.
- Files play from disk; projects of any length need no more than about 600 MB of
  memory for their audio.

MIDI and instruments:

- Alt+Cmd+T adds a MIDI track with the synth. Double-click an empty part of it to make
  a one-bar clip, double-click a clip to edit it in the piano roll (E shows and hides
  it in the mixer's place). Cmd+D duplicates the selected clips; Alt+drag copies one.
- In the piano roll: click to add a note (you hear it), drag a note to move it (Alt
  copies), its edges to resize it, drag on empty space to select, double-click to
  delete. Up and Down transpose (Shift: an octave), Q quantises to the value in the
  toolbar with its strength (and the ends, if ticked). Drag the velocity bars; Lanes
  adds controller lanes (pitch bend, mod wheel, sustain, aftertouch, any CC): click to
  add an event, drag it, double-click to delete it, Alt+drag to draw a line.
- Every connected MIDI keyboard plays the armed MIDI tracks (Auto monitoring), or
  every track whose monitoring is On; the track's "MIDI: All" button picks a device
  and a channel; File > Audio Settings switches keyboards off. R records the armed
  MIDI tracks with the audio ones, with the count-in, punch and metronome.
- The mixer lists a MIDI track's instrument first; click it for its editor (the
  sampler shows its waveform and loop, the drum sampler its pads: drop WAV or AIFF
  files on them), right-click to change, bypass or remove it. Instrument parameters
  can be automated like effect parameters.
- Shift+Cmd+. (Transport > Panic) stops every note and sound of every instrument at
  once, should anything ever keep sounding; playback goes on.
- Cmd+I imports MIDI files (one track per part; channel 10 gets the drum sampler);
  File > Export MIDI File... writes the MIDI tracks as a type 1 or type 0 file.

Plugins:

- At launch the app looks for new or changed plugins (VST3; Audio Units on macOS; LV2
  on Linux) in the background, each in a helper program of its own, so a plugin that
  crashes or hangs while being scanned cannot take the app down: it goes on the "Not
  Loaded" list of File > Plugin Manager..., where Retry tries it again. The Plugin
  Manager also rescans everything and adds folders of your own.
- B shows the plugin browser: search, filter by format, type and maker, star your
  favourites. Drag an effect onto a track (it goes last in the chain) or between the
  slots of a mixer strip; drag an instrument onto a MIDI track to replace its
  instrument, or onto empty space for a new MIDI track; or double-click an item. The
  mixer's "+ Effect" and instrument menus list plugins by maker too.
- A plugin opens its own editor in a window that stays over the app (and remembers
  where it was); "Generic Editor" in its header shows plain controls instead. The
  header shows the latency and how much of the audio time it takes; a plugin that
  takes too long is flagged, never switched off by itself.
- A project with a plugin that is not installed opens anyway: the slot says
  "(missing)", the sound passes through (an instrument is silent), and its settings are
  saved untouched until the plugin is back. File > Open Without Plugins opens a project
  with every plugin off (load each from its slot's menu); if a plugin crashes the app,
  the next start keeps that one off and offers to open the project again.

Samples and presets (B opens the browser):

- Samples: "Add Folder..." lists a folder's WAV, AIFF, FLAC and MP3 files. A click
  previews one (the switch and volume above the list), a double-click imports it at the
  playhead, or drag it onto a track, the sampler or a drum pad. The star keeps favourites.
  Loops play at their own speed; "Fit to Tempo" (right-click the clip) brings one to the
  project's.
- Presets: the "Presets" button of an instrument, effect or plugin window saves what it
  holds under a name and loads it again (undoable). The browser's Presets page lists them
  all, with a factory drum kit and synth sounds: drag one onto a track or mixer slot.

Takes: set a loop region, switch Loop on (Punch off) and record. It starts at the loop
start and goes round until you stop; audio and MIDI tracks alike. The clip plays the last
complete pass; its "3/4" tag opens the list, and T / Shift+T step through the takes of the
selected clips (undoable).

Groups and sidechain: Track > New Group, or the output button at the top of a track's mixer
strip, sends tracks into a group; the group strip has its own effects, fader, mute and solo
(S). In a compressor's window, or a plugin's that has a sidechain input, "Sidechain:"
chooses the track it listens to (the track is tapped after its effects, before its fader).

Stretching: Alt+drag the end of an audio clip to make it play slower or faster (50 % to
200 %) without changing its pitch; its name shows the percentage. Right-click the clip for
"Fit to Tempo", which takes the file as a whole number of bars, and "Original Speed". The
stretched copy takes a moment to make; the clip is silent meanwhile.

Effects, buses and automation:

- Every mixer strip lists its effects (inserts): "+ Effect" adds an equaliser,
  compressor, limiter, delay or reverb; click one to open its editor; right-click it
  to bypass, move or remove it. Track and bus effects come before the fader, the
  master's after it. All of it works while playing.
- Shift+Cmd+T adds an aux bus. "+ Send" in a track strip sends the track to a bus (or
  a new one); drag along the send to set its level, double-click it for 0 dB,
  right-click it to make it pre-fader or remove it. A bus strip's name can be
  renamed with a double-click; right-click deletes the bus.
- The equaliser's window shows its response curve: drag a band's handle for
  frequency and gain, use the wheel for its width (Q), double-click to switch it on
  or off. The compressor's shows its curve and gain reduction, the limiter's its
  gain reduction. Values can also be typed (in Hz, dB, ms).
- The delay follows the tempo when Sync is on; a delay's or reverb's tail rings on
  after you stop. Export's "Include tail" lets the file run on until it has died away.
- A shows the automation lanes: choose a target in each header (volume, pan, a send,
  any effect parameter), click to add a point, drag to move it, double-click to
  delete it, Alt+drag a segment to curve it; right-click to clear the lane or turn
  automation off. Buses and the master have rows of their own. Automated controls
  follow their lane.
- Effects that delay their output (the limiter looks 1.5 ms ahead) are compensated:
  everything else is delayed to match, so tracks, buses and sends stay aligned.

| Action | Shortcut |
|--------|----------|
| Play / pause | Space |
| Stop (back to where playback started; again: to the start) | Return |
| Loop / Snap / Mixer | L / N / X |
| Undo / Redo | Cmd+Z / Shift+Cmd+Z |
| Delete the selected clips | Backspace or Delete |
| Split at the playhead | S |
| Cut / copy / paste clips (or notes) | Cmd+X / Cmd+C / Cmd+V |
| Crossfade the selected clips | Alt+Cmd+F |
| New track | Cmd+T |
| Import audio or MIDI / Export mix | Cmd+I / Cmd+E |
| New / Open / Save / Save As project | Cmd+N / Cmd+O / Cmd+S / Shift+Cmd+S |
| Zoom in / out / to fit | Cmd+= / Cmd+- / Cmd+0 (or Cmd + wheel, or pinch) |
| Record / stop recording | R |
| Discard the recording in progress | Cmd+. |
| Metronome / count-in / punch | K / Shift+K / P |
| Automation lanes on/off | A |
| New aux bus | Shift+Cmd+T |
| Audio settings | Cmd+, |
| Theme: Neon Grid / Acid Terminal / Synth Chrome | Cmd+1 / Cmd+2 / Cmd+3 |
| All animations off (again: back on) | Shift+Cmd+A |
| New MIDI track | Alt+Cmd+T |
| Duplicate the selected clips (or notes) | Cmd+D |
| Piano roll / quantise | E / Q |
| Transpose the selected notes (Shift: an octave) | Up / Down |
| Export MIDI file | Alt+Cmd+E |
| Panic: stop every note and sound | Shift+Cmd+. |
| Plugin browser | B |

(Ctrl instead of Cmd on Windows and Linux.)

Help:

- Help > Check for Updates... looks for a newer version now; Check for Updates at Launch
  and Include Pre-releases (release candidates, to try versions before everyone) are
  switches. Skip This Version in the update panel stops offering a version at launch.
- Help > Send Crash Reports switches crash reports on or off; Privacy... says what they
  contain. Help > Open Log Folder shows the logs (one per session) and the crash reports
  kept on the computer, to send them if something goes wrong.
- About MICINSTATION (in the MICINSTATION menu on macOS, in Help elsewhere) shows the version, the commit it
  was built from and every licence.

Appearance: View > Theme chooses one of three themes (Neon Grid, the default; Acid
Terminal; Synth Chrome), which applies at once to every window; Show Previews puts
them side by side. View > Animations sets how much moves: Full, Reduced (no moving
backgrounds, glitches or panel transitions) or Off, and each effect on its own; by
default the app follows the system's "Reduce motion". Both are kept in the user
settings, not in projects.

Co-op (Phase 9): Co-op > Host a Session... opens a copy of the open project in a
session, on a server whose server link you got from whoever runs it
([docs/SERVER.md](docs/SERVER.md)); the copy goes into `Documents/MICINSTATION/Co-op`
and the original stays as it is. Co-op > Session... shows the invite to send to your
friends (Copy, New Code, Revoke), who joins, and lets the host remove participants,
hand the host role over or close the session. Friends click the invite (or paste it
into Co-op > Join a Session...) and choose the name the others will see. Whoever edits
a track (its clips, notes, mixer, effects, automation) holds it: the others see their
colour on its header and strip and cannot change it until they are done (30 s after
their last edit); the tempo, the metre, the loop and adding or removing tracks take a
lock on the project the same way. Cmd+Z undoes only your own edits. Arming, inputs,
monitoring, solo, the metronome, count-in, punch, snap and the grid stay yours. Co-op >
Play for Everyone starts everyone who follows the shared transport from your playhead,
together. Leaving, or a session that ends, leaves the copy as an ordinary project; quit
while in a session and the app goes back into it at the next start.

Projects (`.micin`) are small JSON files that refer to the audio files; keep the
audio next to the project (or in a subfolder) and the folder can be moved as a whole.
Projects saved by earlier phases open too, also those saved as `.dawproject` before the
rename (saving one keeps its name). Manual checks with reference files:
[docs/LISTENING_TESTS.md](docs/LISTENING_TESTS.md). How many tracks fit in an audio
callback, stream from disk and record, what each effect costs, what each
instrument's voice costs and what a co-op session costs:
[docs/PERFORMANCE.md](docs/PERFORMANCE.md).

## Repository layout

| Path          | Contents                                                        |
|---------------|-----------------------------------------------------------------|
| `engine/`     | audio engine; never depends on the user interface               |
| `model/`      | project state, timeline time, grid, versioned project files     |
| `controller/` | maps the project onto the engine; shared by every UI            |
| `appearance/` | themes (colours, fonts, shapes) and animation settings; no GUI |
| `net/`        | co-op connections: TLS 1.3 links, frames, a reliable channel    |
| `coop/`       | co-op protocol and a participant's synchronisation; no GUI      |
| `server/`     | the co-op server (its logic, storage, the program, Docker)      |
| `ui/desktop/` | mouse and keyboard interface                                    |
| `ui/mobile/`  | touch interface (placeholder)                                   |
| `app/`        | application entry point                                         |
| `tests/`      | unit tests; `tests/bench/` the benchmarks                       |
| `cmake/`      | build helpers: dependencies, warnings, architecture checks      |
| `services/`   | build information, settings, log, updates, crash reports; no GUI |
| `packaging/`  | signing, installers and the release checks, per platform        |
| `tools/`      | development and release scripts and the update tool            |
| `docs/`       | manual test procedures, performance, licences, privacy, releasing |

Architecture, audio-thread rules and coding conventions are described in
[CLAUDE.md](CLAUDE.md).

## Licence

Copyright © 2026 tavanzz. All rights reserved: the source is published to be read, the
released versions may be installed and used free of charge, nothing may be copied,
modified, redistributed or sold without permission ([LICENSE.txt](LICENSE.txt)).

Third-party components keep their own licences: JUCE (the commercial JUCE 9 licence,
Starter tier), the VST 3 SDK (MIT), Monocypher (CC0 or BSD), sentry-native (MIT), the LV2
libraries (ISC, Linux), the fonts built into the app (SIL Open Font License 1.1) and
Catch2 (Boost Software License 1.0, tests only). See
[docs/THIRD_PARTY.md](docs/THIRD_PARTY.md); Help > About shows them in the app.
