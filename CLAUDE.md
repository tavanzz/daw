# CLAUDE.md

Working notes for Claude Code and for humans. Keep this file current: update it in
the same commit as any change to the architecture, the rules, the commands or the
phase status.

## Project

A cross-platform digital audio workstation (DAW). Final targets: Windows, macOS,
Linux, iOS/iPadOS and Android. A personal project today, built so it can become a
commercial product.

- C++20, JUCE 9.0.4 (CMake FetchContent, no Projucer; one patch of ours on macOS, see
  Microphone permission and `cmake/patches/README.md`), Catch2 3.16.1 for tests.
- CMake ≥ 3.25 with Ninja, driven by `CMakePresets.json`.
- Development happens locally on macOS (Apple Silicon), the primary test platform:
  build and run the app there. Windows and Linux are verified through GitHub Actions.

## Architecture

Modules with one-way dependencies:

| Module        | Purpose                                                           | May depend on                    |
|---------------|-------------------------------------------------------------------|----------------------------------|
| `engine/`     | audio engine: processing graph, transport, mixer, DSP, audio I/O  | non-GUI JUCE modules             |
| `model/`      | project state (tracks, clips, parameters), versioned project files | non-GUI JUCE modules            |
| `controller/` | maps the model onto the engine: session, undo, loading, export, timeline view math | engine, model, non-GUI JUCE |
| `appearance/` | theme values (colours, fonts, shapes, meter styles, effects) and animation settings, for every UI | non-GUI JUCE modules |
| `services/`   | what the app needs around the audio: build information, user settings, log, updates, crash reports | non-GUI JUCE modules |
| `net/`        | connections of co-op sessions: TLS 1.3 links, frames, a reliable channel | non-GUI JUCE modules, Mbed TLS |
| `coop/`       | co-op sessions: the protocol, a participant's synchronisation | model, net, non-GUI JUCE modules |
| `server/`     | the co-op server: sessions, their one order, locks, invites, storage | model, net, coop, non-GUI JUCE modules |
| `ui/desktop/` | mouse and keyboard interface                                      | controller (and the co-op types it exposes), engine, model, appearance, services, JUCE GUI |
| `ui/mobile/`  | touch interface (placeholder only, not built yet)                 | controller, engine, model, appearance, services, JUCE GUI |
| `app/`        | entry point, connects the modules                                 | everything                       |
| `tests/`      | unit tests for engine, model, controller, appearance and services; UI tests for ui/desktop | everything but app (they run the app's plugin scanner program, linking none of its code) |

- `engine` never depends on any UI. `engine` and `model` don't depend on each other
  nor on `controller`; `controller` maps the model onto the engine. `appearance`
  and `services` depend on no other module, and only the UIs (and `app`) use them.
- Enforced by the CMake target graph and by the `architecture.*` CTest tests
  (`cmake/CheckArchitecture.cmake`): they fail if `engine/`, `model/`, `controller/`
  or `appearance/` include GUI JUCE modules, `JuceHeader.h` or `daw/ui/...`, if
  `engine/` and `model/` include each other or `controller/`, or if `appearance/` or
  `services/` includes another module or is included by `engine/`, `model/`,
  `controller/` (or each other), or if `net/` includes any other module, `coop/` the
  engine, the controller, `appearance/` or `services/`, `server/` the engine, the
  controller, `appearance/` or `services/`, or `engine/`, `model/`, `appearance/` or
  `services/` include `net/`, `coop/` or `server/` (the controller includes no server).
- Every module has public headers in `include/daw/<module>/` and private code in
  `src/`. Namespaces: `daw::engine`, `daw::model`, `daw::controller`,
  `daw::appearance`, `daw::services`, `daw::ui::desktop`.
- JUCE is compiled once into the internal static library `daw::juce`
  (`cmake/JuceLibrary.cmake`), with JUCE's own flags. Include JUCE module headers
  directly (`<juce_audio_basics/juce_audio_basics.h>`), never `JuceHeader.h`.
- Plugin hosting (Phase 7): `daw::juce` compiles JUCE's VST3 host everywhere, AU on
  macOS and LV2 on Linux (no VST2, LADSPA or ARA). `engine` and `controller` use the
  headless module (`juce_audio_processors_headless`: formats, instances, parameters,
  no editors); JUCE's full formats, which make editors (`juce_audio_processors`,
  `addDefaultFormatsToManager()`), belong to the UIs and the app (checked by
  `architecture.detects_plugin_editors_in_engine`). The SDKs' licences ship with the
  app (`Licences/`, `docs/THIRD_PARTY.md`).
- Anything both UIs will need (waveform peaks, meter values, transport state) lives
  in `engine` or `model`, never in a UI module.
- Build information (Phase 8): `services::buildInfo()` is what this build is: product
  name, semantic version (`DAW_VERSION` = the project's version plus
  `DAW_VERSION_SUFFIX`, e.g. "-rc.1", which the release workflow takes from the tag),
  commit and its date (`cmake/BuildCommit.cmake`, rerun at every build, rewriting the
  header only when they change; "unknown" without git), build type, platform, the
  running slice's architecture, bundle id, update id and repository URL. The identity is
  set once in the top-level `CMakeLists.txt` (product name "MICINSTATION", logo text "MIC
  IN STATION", bundle id `io.github.tavanzz.micinstation`, publisher "tavanzz").
  `MICINSTATION --version` prints `BuildInfo::describe()`; such diagnostic runs never
  hand over to a running copy of the app. The app icon is drawn by
  `tools/make_app_icon.py` (`app/resources/AppIcon.png`; JUCE makes the .icns and
  .ico); macOS opens `.micin` files with the app, and `.dawproject` ones without claiming
  them (`app/resources/Info.plist.in`, which must hold no semicolon).
  Windows programs carry their C++ runtime (`CMAKE_MSVC_RUNTIME_LIBRARY`, static, for
  every target). On Linux JUCE does HTTPS with libcurl, opened only when first used
  (`JUCE_LOAD_CURL_SYMBOLS_LAZILY`): building needs its header, running does not.
- The rename (Phase 8): up to v0.8.0-rc.4 the app was called "DAW" (bundle id
  `io.github.tavanzz.daw`). Two values keep that name for ever (`DAW_PREVIOUS_PRODUCT_NAME`,
  `DAW_UPDATE_ID`): update manifests name the app by `BuildInfo::updateId`, the old bundle
  id, since copies of the old app accept nothing else (as Windows knows the installation by
  its AppId), and `services::NameMigration` takes over the old name's data once, before the
  settings and the log open (`AppController`): when the new name has no settings file and
  the old one has, the settings folder is copied (the settings file renamed, so an old copy
  still finds its own; files already there are kept), the session logs move (renamed, so
  rotation counts them) with the crash reports, kept and waiting; a run with
  `--settings-dir=` renames them in place; the log says what was taken over. In the code,
  targets, namespaces, CMake and environment variables, secrets and the repository the
  name stays "daw".
- User settings (Phase 8): `services::UserSettings` is the one place that reads and
  writes `DAW.settings` (JUCE's PropertiesFile XML, in `UserSettings::defaultFolder()`:
  `~/Library/Application Support/DAW` on macOS, `%APPDATA%\DAW`, `~/.config/DAW`), with
  typed values: audio device, MIDI inputs switched off, appearance (the appearance
  module's JSON), plugin window positions, the last project, latency offsets per device
  pair and rate, what the first launch has decided, crash-report consent, update
  preferences, co-op preferences ("coop": the name, the last server link, follow; a key
  added in version 1, which older versions keep). Versioned like project files: "settingsVersion" (`currentSettingsVersion`)
  and a chain of migrations run on opening (0, as v0.7.0 wrote it, to 1: the offsets
  gathered into one JSON object, a device or theme already there counts as chosen).
  Settings from a newer version are read as far as understood; their version is never
  lowered and unknown keys stay. Any change to what a key holds bumps the version and
  adds a migration, with a test that opens the previous version's file. `--settings-dir=`
  gives a run settings of its own (the plugin catalogue and the crash marker live next
  to them), and such a run never hands over to a running copy. `Plugins.json` from a
  newer version keeps its folders and favourites and its plugins are scanned again.
- Local log (Phase 8): `services::AppLog` is JUCE's current logger from the start of
  `AppController` to its end, so `juce::Logger::writeToLog()` logs from the message
  thread and worker threads (never the audio thread). One file per session ("DAW
  <start time>.log", to the millisecond) in `AppLog::defaultFolder()`
  (`~/Library/Logs/DAW` on macOS, `Logs` next to the settings elsewhere, or under
  `--settings-dir`), the last 20 kept, at most 4 MB each, flushed line by line; the home
  folder is written "~". The app logs its build and the system, the settings' version
  and migration, a previous session that did not end with `AppLog::endOfSessionLine`,
  plugins kept off after a crash, the audio device and MIDI inputs when they change,
  each finished plugin scan with what failed, the project's file name when it changes or
  is saved, and the end of the session; the desktop UI logs every alert it shows
  (`MainComponent::showError()`), dropouts and exports. Help > Open Log Folder
  (`ui::desktop::AppServices`, what the app hands the UI for the Help menu).
- Signed updates (Phase 8): every release carries an `update.json`
  (`services::manifest`): `{"format": 1, "payload": <Base64 of the payload JSON>,
  "signature": <Base64>}`, the signature Ed25519 (`services::ed25519`, Monocypher 4.0.2,
  pinned by SHA-256 in `cmake/Dependencies.cmake`) over the payload's exact bytes, so
  JSON formatting never matters. The payload names the app (`bundleId`), the version
  (`services::SemanticVersion`: Semantic Versioning 2.0.0 order, release candidates
  before their release), date, notes (Markdown), release page and per platform key
  (`manifest::platformKey()`: "macos", "windows-x86_64", "linux-x86_64") the file's
  URL, size and SHA-256 (`sha256Of()`, JUCE's `juce_cryptography`). `manifest::read()`
  checks the signature before reading anything else; the public key comes from the
  build (`DAW_UPDATE_PUBLIC_KEY`, `updatePublicKey()`; empty: nothing can be installed).
  `daw_update_tool` (`tools/update-tool/`) makes the key pair (`keygen`: the system's
  cryptographic random source, key file readable by its owner only), prints the public
  key, signs payloads, verifies manifests and hashes files. Tests: RFC 8032's vectors,
  another key, a changed payload, a changed file.
- Update checks (Phase 8): `services::UpdateChecker` works on a thread of its own and
  every UI polls `getStatus()` (state idle, checking, upToDate, available, downloading,
  ready or failed; the release, whether it has a file for this platform, the progress,
  the problem, the downloaded file; `getRevision()` changes with it). The stable channel
  reads `<repository>/releases/latest/download/update.json` (GitHub's redirect, no API);
  the pre-release channel asks GitHub's releases API for the newest release (by version,
  drafts left out) that has an update.json; `Options::feedOverride` reads one manifest
  instead (tests, `DAW_UPDATE_FEED`). A release is offered only for this app, newer than
  the running version (never a downgrade) and, unless the user asked, not skipped. The
  download (`services::http`: JUCE's URL with redirects, a timeout, progress and cancel;
  `file://` for tests; the User-Agent "DAW/<version>") goes to a ".part" file and counts
  only with the manifest's size and SHA-256. Tests run local feeds of signed manifests.
- Installing updates (Phase 8): `services::UpdateInstaller` puts a verified download in
  place of the running app in two halves. `describeRunningApp()` says what the app is (a
  macOS bundle, a Windows installation, which has `unins000.exe` next to it and is for
  all users under Program Files, an AppImage from `$APPIMAGE`) and why it cannot update
  itself (run from the disk image or from where macOS translocated it, a folder it cannot
  write, not installed): the UI then sends the user to the download. `prepare()`, on a
  worker thread: macOS mounts the .dmg (`hdiutil`), requires the new app to be signed by
  the running app's team when the running app is signed (`codesign`), and copies it next
  to the installed one (`ditto`, quarantine removed); Linux copies the AppImage next to
  the running one, executable; Windows keeps the installer. `finishAfterQuit()`, right
  before the app quits: macOS and Linux leave a shell script (`finishingScript()`) that
  waits for the app's process to end, swaps the new version in (the old one back if that
  fails) and starts it with the given arguments; Windows runs the installer silently for
  the same users into the same folder (`windowsInstallerArguments()`: Inno Setup's
  options), then starts the program of the running app's name. Text files the app
  writes for other programs (scripts, envelopes) use LF line endings, never JUCE's CRLF
  default. A copy of the app from before the rename (DAW) installs the new one under its
  own name and starts that: the new app then hands over at launch
  (`handoverFromPreviousName()`, `Main.cpp`, before anything opens): on macOS the bundle
  `DAW.app` asks a helper (`renamingScript()`) to rename it once the app has quit and to
  open it again with the same arguments (with `--keep-previous-name` if that fails); on
  Windows the program run as `DAW.exe` (a copy the installer leaves for that one time)
  starts `MICINSTATION.exe` with the same arguments; both quit at once, never in the way
  of the copy they start (`moreThanOneInstanceAllowed()`).
- Crash reports (Phase 8): `services::CrashReporting` runs sentry-native 0.17.4 (pinned
  by SHA-256) with the inproc backend (at a crash the crashing thread's stack is walked
  and written to the crash database: addresses and modules, no memory) and no transport
  of its own: at the next start sentry hands each stored envelope to
  `receiveEnvelope()`, which keeps only the event and scrubs it (`scrubEvent()`: version,
  release, OS name and version, architecture, signal, stack, modules, and a "plugin" tag
  with what the crash marker saw; no user, computer name, breadcrumbs, messages, extra
  or other contexts; the home folder written "~" in every string). The scrubbed report
  is always kept as JSON in the log folder's `Crashes` (the last 20); it goes to the
  outbox, and from there to Sentry's envelope endpoint on a thread of its own, only if
  the user allowed it (`UserSettings::getCrashReportConsent()`) and the build has a DSN
  (`DAW_SENTRY_DSN`, `BuildInfo::crashReportsDsn`); refusing empties the outbox, and a
  report waits at most 30 days. `AppController` starts it right after the crash marker,
  so sentry's handler runs first and hands the signal on to the marker's (sentry chains
  to the handlers it found). `daw_crash_probe` (tests) crashes on purpose; the test
  reads the report of the next start and checks that it names neither the user's home,
  nor the computer, nor a project. `docs/PRIVACY.md` says what is sent and kept.
- Help menu, About and updates in the desktop UI (Phase 8): the app hands the UI an
  `AppServices` (log folder, licences folder, how the copy is signed, the user
  settings, the update checker, crash reporting, why this copy cannot update itself, and
  `installUpdate`). Help has Check for Updates..., Check for Updates at Launch, Include
  Pre-releases, Send Crash Reports (off without a DSN), Privacy... (the repository's
  `docs/PRIVACY.md`) and Open Log Folder; About and Check for Updates are in the
  application menu on macOS, at the top of Help elsewhere. `AboutPanel` shows the build
  (version, commit, platform, the project format, network protocol and settings
  versions, the signature), links, Steinberg's VST trademark and every licence shipped
  in `Licences/` (the app's own, `THIRD_PARTY.md`, each component's). `UpdatePanel`
  shows the checker's status and the release notes; "Update Now" downloads, verifies and
  installs in one click, "Skip This Version" saves the version, "Later" closes; a copy
  that cannot replace itself offers the download page. `AppController` checks 5 s after
  launch when the user wants it and offers a release found then once; installing refuses
  while recording, offers to save, prepares the update on a thread of its own, then
  calls `finishAfterQuit()` and quits. A project from a newer version
  (`model::newerFormatMessage`) is refused with a "Check for Updates" button.
- First launch (Phase 8): `FirstLaunchPanel` asks, page by page, only what
  `UserSettings::getFirstLaunchPages()` says is undecided: the audio output (JUCE's device
  selector with no inputs, so nothing asks for the microphone; Test plays a tone), the
  theme (the previews, applied as they are clicked), and crash reports (Send / Don't
  send, neither chosen until the user picks; only in builds that can send). Finishing
  marks the device and the theme as chosen and stores the answer; closing the window
  counts as no consent. Settings from v0.7.0 already have a device and a theme.
- Release checks in the app (Phase 8): with `--settings-dir=` the app can run checks for
  the release workflow and quit on its own. `--smoke-test=new` (`app/src/SmokeTest`)
  scans a plugin given with `--smoke-plugin=` through the app's own scanner program, makes
  a project (an audio track with a tone and the plugin, a MIDI track with the synth and a
  note), saves it, opens it again from the disk and, after three seconds of updates,
  writes what it finds to `--smoke-result=` as JSON (opened, tracks, clips, notes, the
  plugin ready, unavailable plugins, version); `--smoke-test=<project>` opens a given
  project (one from a newer version must be refused). `--update-test=<json>` checks
  (`DAW_UPDATE_FEED`, `DAW_PRETEND_VERSION`), downloads, verifies and installs the update
  as a user would, reports the outcome, and the new version starts with
  `--smoke-test=new` and the same settings when `--smoke-result=` is given. On Windows the
  helper is a batch script (`windowsFinishingScript()`): it waits for the app, runs the
  installer and starts the new version as the user, never elevated.
- macOS packaging (Phase 8, `packaging/macos/`): `sign.sh` signs inside out (the plugin
  scanner, then the bundle) with the hardened runtime, a secure timestamp and the
  entitlements in `App.entitlements` / `Scanner.entitlements`: microphone (the app),
  `disable-library-validation` (plugins from other developers) and
  `allow-unsigned-executable-memory` (plugins protected by PACE/iLok decrypt their code in
  memory: with the hardened runtime a scan of this Mac's plugins lost 125 of them without
  it, and with it found 696 with one timeout, KICK808's VST3, as in Phase 7; Ableton Live
  and GarageBand carry the same three). Identity "-" signs ad hoc (no Apple
  account: it runs, Gatekeeper asks). `notarize.sh` sends a file to Apple's notary service
  (App Store Connect API key), waits, prints the log on refusal, staples and validates;
  the app and then the .dmg are both notarised and stapled. `make-dmg.sh` makes a
  compressed .dmg with a link to /Applications (signed when there is an identity);
  `verify.sh` checks a .dmg as a user's Mac would: signature and entitlements, both
  architectures, and when signed Developer ID, the hardened runtime, stapled tickets and
  Gatekeeper's verdict on a quarantined copy. `DAW_RELEASE_SYMBOLS` adds debug symbols to
  optimised builds (the release workflow keeps them apart: dSYM, PDB, debug files).
  `--smoke-test=scan` scans every plugin of the computer and lists the failures, to
  compare a hardened build with a development one. The release checks' runs open no
  audio device (build machines have none, and an interface with inputs may make macOS
  ask for the microphone first) and load audio at 48 kHz.
- Windows packaging (Phase 8, `packaging/windows/DAW.iss`): an Inno Setup 6 installer,
  x64, English or Italian. Its AppId never changes (Windows knows the installed app and
  replaces it by it, also under its previous name). `PrivilegesRequired=lowest` with the
  override dialog: "only for me" (`%LOCALAPPDATA%\Programs\MICINSTATION`, no
  administrator, updates without elevation) or "for all users" (Program Files);
  `/CURRENTUSER` and `/ALLUSERS` choose it silently. Start menu entry, optional desktop
  icon, `.micin` owned and `.dawproject` opened by the app (registered for the same
  users), the licences beside the program; uninstalling leaves settings, logs and
  projects. Replacing an installation of DAW (decided at `ssInstall`: `DAW.exe` there,
  `MICINSTATION.exe` not), it stays in that folder, takes away the old shortcuts,
  scanner and file types, and leaves a copy of the program as `DAW.exe`, which the old
  app starts after updating; the next update removes it. Programs and installer are signed with SSL.com eSigner when its secrets
  exist (not yet: the Inno uninstaller is never signed).
- Linux packaging (Phase 8, `packaging/linux/`): `make-appimage.sh` puts the app, its
  scanner and licences (`usr/bin/Licences`, where the app looks), the desktop file
  (`io.github.tavanzz.micinstation.desktop`), a 512 px icon and the `.micin` and
  `.dawproject` MIME types in an
  AppDir, lets linuxdeploy bundle the libraries not every distribution has (ALSA, X11,
  fonts and libcurl stay the system's) and packs it with appimagetool and the static
  type-2 runtime (no libfuse2). Tools at pinned versions, checked by SHA-256. Built on
  Ubuntu 24.04: glibc 2.39 and newer.
- Release workflow (Phase 8, `.github/workflows/release.yml`, `docs/RELEASING.md`): a
  tag `vX.Y.Z` (or `-rc.N`, a pre-release) must agree with the project's version;
  `prepare` writes the notes (`tools/release_notes.py`: commit subjects since the
  previous release, merges and "CI:" commits left out, warnings for what is unsigned) and
  takes the update key (the secret, or a throwaway one for the run, kept a day as an
  artifact; `.github/actions/update-key`). Then on each platform: Release build with
  symbols, every test (macOS: both slices, Intel under Rosetta), symbols kept apart,
  signing and packaging, the signature checks, and `packaging/release_checks.py`: the
  installed app's smoke test with the VST3 test plugin, a `.dawproject` copy of its
  project and a newer project, on Windows
  for one user and for everyone then uninstalled; and the update end to end (an
  installed copy pretending to be 0.0.1 refuses a bad signature, a tampered file and an
  older version, then installs the new one, which starts and passes the smoke test);
  and, with the update key, the update from the previous release (`previous`: the newest
  published one, downloaded with `gh`, installed as a user would, updates itself to this
  build from a local feed; the new version must start under its own name, also when the
  old one was DAW, take over the old copy's settings and pass the smoke test; on
  Windows, then uninstalled with nothing left). Files are named after `APP`, the
  workflow's product name.
  `server-image` builds the co-op server's image natively on x86-64 and ARM runners,
  probes it, and (tags only) pushes `ghcr.io/<owner>/micinstation-server:<version>-<arch>`;
  `server-manifest` joins them into `<version>` (and `latest` for releases).
  `publish` (tags only) writes `update.json` (`tools/make_update_payload.py`, signed by
  `daw_update_tool`), `SHA256SUMS.txt`, uploads symbols to Sentry when configured and
  makes the GitHub Release; `check-feed` reads the published `update.json` as the app does
  and checks its signature. Run by hand it does everything but publish.
- Network protocol (Phase 8): `model::networkProtocolVersion` is the version of what
  two copies of the app exchange (Phase 9), apart from the project format: bump it
  whenever what peers send changes. `isCompatibleNetworkProtocol()` accepts only the
  same version for now.
- Project changes as data (Phase 9, `model/ProjectChanges.h`, `ChangeRecorder.h`,
  `SharedProject.h`): a `ProjectChange` sets a property, inserts, removes or moves a child,
  found by a `NodePath` from the root (tracks, clips, buses, effects and sends by id, lanes
  by target, anything else by its index among siblings of its type), with the value before
  and after (the child, as a copy). `applyChanges()` applies a `ChangeSet` all or nothing,
  checking that what each change expects is there (values compared exactly,
  `isSameValue()`: 1 is not 1.0); `inverted()` undoes one. `ChangeRecorder` listens to a
  project state and keeps a shadow copy of it, so every change (setters with or without an
  UndoManager, undo, redo) becomes a ProjectChange with its value before; with recording
  off it only follows. `scopesOf()` says what a change needs locked: the innermost track,
  bus or master on its path (the master volume too), else the project; adding or removing a
  track or bus also needs that track or bus. Personal settings (`isPersonalProperty()`: arm,
  input, monitoring, MIDI input and solo of a track; snap, grid, metronome, count-in,
  punch, recording format and the id range of the project) are followed but never recorded
  or shared; `sharedCopy()` / `sharedChange()` leave them out and write file paths
  relative to the copy's folder, `localCopy()` / `localChange()` make paths absolute and
  give default personal settings. In a session each participant makes ids in a range of
  their own (`setIdRange()`, `idRangeOfParticipant()`: n * 2^40 up), still the largest + 1
  within it. `checkChange()` refuses what would make a project malformed (children a node
  may not have, containers twice or before items, taken ids, personal settings, changing
  an id). Tests make random edits through the model (`tests/support/RandomProjectEdits`).
- Co-op protocol (Phase 9, `coop/Wire.h`, `coop/Messages.h`): `Writer` / `Reader` write
  little-endian integers, LEB128 varints (signed ones zig-zag), doubles bit for bit,
  UTF-8 strings, vars with their exact type, trees, paths and changes; a change's new
  binary or string value goes as the one range that changed (a note moved in a clip of a
  thousand costs a few bytes). `Reader` treats its input as hostile: counts are checked
  against the bytes left before anything is allocated, nesting is limited, strings must be
  UTF-8, and any fault fails the whole read. Frames start with a `FrameKind`: the client's
  `Hello` (magic "MICN", protocol and project format versions, then the request: create,
  join or rejoin a session), `Welcome` or `Refused` (whose layout never changes, nor the
  start of Hello, so any two versions can tell each other why they cannot talk;
  `describe()` says what to do), then channel frames carrying `Message`s (a variant whose
  index is the tag: append only). Project trees in uploads and snapshots are compressed
  (zlib), decompressed in pieces up to the announced size. A golden test fixes the bytes
  of the handshake.
- Connections (Phase 9, `net/`): Mbed TLS 4.1.1 LTS with TF-PSA-Crypto (pinned by SHA-256,
  built by its own CMake; thread safe through `net/mbedtls/`: `MBEDTLS_THREADING_ALT` with
  std::mutex, the same on every platform; `initialiseTls()` once). `ServerIdentity` is an
  ECDSA P-256 key and a self-signed certificate valid for a century (`loadOrCreate()`
  keeps them in a folder, the key readable by its owner only); clients pin the SHA-256 of
  its public key (`getFingerprint()`, Base64url, 43 characters) instead of asking
  certificate authorities, so a server needs no domain. `Link` is one end of a connection
  carrying frames, polled by its owner. `TlsClientLink` and `TlsServer` (TLS 1.3 only)
  run each connection on a thread of its own over JUCE's sockets: connect in 2 s attempts
  (so closing never waits long), handshake, the fingerprint check, then frames (`FrameReader`:
  32-bit length, then the bytes; empty frames keep a quiet link alive) written in pieces of
  64 KB between short reads, so two peers sending much at once never wait for each other;
  silence for 20 s closes a link; problems are written for the user. `TlsServer` accepts at
  most 64 connections and wakes its owner's loop (`getActivity()`). `ReliableChannel`
  numbers messages, delivers them once and in order, keeps early ones aside, acknowledges,
  sends again after 1 s and at once on a new link (`resume()` with what the peer has);
  unreliable messages go once. Tests run it over `tests/support/SimulatedNetwork` (a clock
  of its own, random delays, loss, duplicates, broken links) and TLS over loopback (a
  wrong fingerprint is refused, a client speaking HTTP does no harm).
- The co-op server (Phase 9, `server/`): `server::Server` is its logic, deterministic, over
  links it is given and a clock it is told (the program passes the wall clock). A
  connection says `Hello` within 10 s: create a session (one of `ServerOptions::hostKeys`,
  compared in constant time), join one (its invite code: 10 Crockford Base32 characters
  from the system's random source, valid 24 h, `normaliseInviteCode()` forgives case,
  dashes, O and I/L), or rejoin (session id and the participant's token, kept only as its
  SHA-256); other protocol or project format versions are refused with `Refused`, and 10
  failed attempts from one address in 10 minutes block it for 15. Each participant has a
  `ReliableChannel` that outlives its connections: back after a drop, they get what they
  missed (`Welcome::resumed`), else a `ProjectSnapshot` and `Welcome::lastTransaction`.
  A session keeps its project in the shared form; a `Transaction` is dealt with once (by
  its client sequence), refused if a scope it needs (`model::scopesOf()`) is held by
  someone else, if it changes the tempo, the metre or an effect chain's structure while
  anyone records, if a change is malformed (`model::checkChange()`, file paths that are
  not `coop::isSafeSharedPath()`, "Audio/..." without "..") or does not find what it
  expects; otherwise it is applied (all or nothing), the author takes its scopes' locks,
  and it goes to everyone with the next sequence. Locks go after 30 s unused (not while
  their holder records), 30 s after their holder dropped out, or at once when they leave.
  The host renews or revokes the invite, removes participants, hands the role over (leaving
  hands it to someone else), closes the session (everyone gets `SessionEnded`). Presence
  goes on at most 20 times a second, `Ping` is answered at once, "Play for Everyone"
  starts 0.3 s later on the server's clock. Sessions nobody joins for 30 days go.
  `SessionStore` keeps each session in `<data>/sessions/<id>/`: `session.json`
  (participants, invite, files), `project.bin` (sequence and project, exact) and
  `journal.bin` (transactions accepted since), written through temporary files; joins,
  uploads, removals and invites are saved at once, the rest every 5 s; a server that
  crashes replays the journal. Its log has ids, numbers and reasons, never names, contents
  or addresses. Tests drive it with `tests/support/TestPeer` over the simulated network.
- The server program (Phase 9, `server/program/`, `docs/SERVER.md`): `micinstation-server`
  runs `server::Server` over a `TlsServer` with the wall clock (options or `MICINSTATION_*`
  variables: data folder, port, bind and public address, limits). Its data folder holds
  the identity, `host-keys.txt` (one per line, readable by its owner only; the first start
  makes one and prints its host link once) and the sessions; `--links`, `--new-host-key`,
  `--revoke-host-key` manage them, `--probe <link>` connects as the app does (a wrong host
  key on purpose: a refusal proves TLS, the fingerprint and the protocol). The CMake option
  `DAW_SERVER_ONLY` builds only model, net, coop and server with JUCE's core, events and
  data structures (no curl, Monocypher, sentry or tests); `server/Dockerfile` builds that
  on Ubuntu 24.04 (JUCE's juceaide still needs FreeType and Fontconfig to configure) into
  an image that runs as a user of its own with `/data` as a volume;
  `server/docker-compose.yml` maps port 443 to 7443.
- A participant's copy (Phase 9, `coop::Client`): records the project's changes and sends
  them a transaction at a time (`setTransaction(name, undo step)`, `flush()`), shown in the
  copy at once; `mayEdit(scope)` is true when the scope is free or this participant's, the
  copy is in step and connected (reconnecting: only scopes it holds, for 30 s; then read
  only). A change made in a scope someone else holds is undone at once, with a notice.
  Accepted transactions of others are applied with the recorder off; when one touches a
  scope with transactions still waiting for the server, those are taken back, it is
  applied, and they are applied again (one that no longer fits is dropped when the server
  refuses it). A refused transaction is taken back with what came after it (re-applied
  where it still fits), the step it belonged to leaves the undo history, and a notice
  names who holds the lock. Undo is personal: the inverse of the participant's last step
  as a new transaction, refused (with a notice) while someone else holds its scopes, and
  forgotten when what it changed was changed since. Links come from a factory; the client
  connects, rejoins after a drop (backoff 1 s doubling to 10 s; the reliable channel
  sends the rest), and after a server restart takes its `ProjectSnapshot`
  (`copyPropertiesAndChildrenFrom()`, keeping its personal settings) and sends again the
  transactions after `lastTransaction`. Channel frames that overtake the `Welcome` wait
  for it. Out of step (a gap in sequences, a change that does not apply) it asks for a
  `SnapshotRequest`. It also keeps the participants, locks, invite, others' presence
  (sent at most 20 times a second), transport starts and the server's clock (pings, the
  offset of the shortest round trip of the last 16). Tests: `tests/support/CoopWorld` (a
  server and clients on the simulated network, restartable); the convergence test makes
  thousands of random edits, undos and redos by 2, 3 and 5 participants with latency,
  loss, duplicates, reordering and dropped links, and requires every copy to be the
  server's project byte for byte.
- Files of a session (Phase 9, `coop::FileSync`, owned by the client; `server/FileStore`):
  a participant's second connection (`Hello` with `AttachFiles`, the same token) carries
  `FileMessage`s (frames of kind `files`), so edits never wait behind audio. Files are
  known by the SHA-256 of their content: one's own are hashed before anything refers to
  them (`addLocalFile()`, a piece per update), transactions and the host's upload carry
  their entries (path, hash, size), and the server lists them per session. Uploads ask
  first (`UploadQuery`: how much the server has, or that the session has no room: 20 GB a
  session, 100 GB in all, 4 GB a file), then send 64 KB chunks with 1 MB in flight; the
  server takes them only at the offset it has, hashes them as they come and keeps the file
  as `<hash>` only if the content has its hash (`<hash>.<size>.part` meanwhile, so it
  resumes after a restart), then tells everyone (`FileAvailable`). Downloads ask for 1 MB
  ranges into `<name>.part`, check the hash, and put the file in place (`takeArrived()`);
  a file not on the server yet waits for `FileAvailable` ("incoming"); a second path with
  the same content gets a local copy, and a file already in the copy with the right hash
  is not downloaded. Both directions start again from what the other side has after a
  drop, or after a second without progress (TCP keeps order; the simulated network may not:
  `SimulatedNetwork::Conditions::ordered`). Paths must be `coop::isSafeSharedPath()`.
- Shared transport (Phase 9): the client keeps the server's clock (pings every 2 s, the
  offset of the shortest round trip of the last 16, measured again on every connection;
  `serverTime()`, `localTime()`, `clockUncertainty()` = half that round trip). A
  `TransportStart` names a moment on the server's clock; `streamSampleHeardAt()` turns a
  local moment into the engine's stream sample heard then (the block's start and its
  `midi::hostSeconds()` time, published by the engine with a sequence lock as
  `Engine::getStreamClock()`, plus one block and the output latency), and
  `Engine::playAt()` (`Session::playAt()` in ticks) starts the transport from a position
  on that exact sample: playback that runs fades out at once and waits there (so streamed
  audio loads), it does not wait for audio still loading, any other transport command
  cancels it, recording ignores it. Bit-identical for any block sizes (tested).
- Co-op in the controller (Phase 9, `Collaboration.h`, `CoopSession.h`): a `Session` with a
  `Collaboration` (`setCollaboration()`) asks it before every edit: each edit names the
  scopes it touches (`startEdit(name, scopes)`; personal settings none; non-undoable
  shared settings, the loop and automation modes, `startSharedSetting()`), an edit someone
  else's lock forbids does nothing and says why (`takeEditProblem()`: "Ann is editing track
  \"Bass\"."), and its changes are a transaction of the participant's undo step (a gesture
  one step, sent every 100 ms: `Client::setFlushInterval()`); `undo()`, `redo()` and their
  names are the collaboration's, and the Session's own UndoManager is emptied every update.
  Imported files and samples are copied into the participant's folder of the copy
  (`Audio/<participant>/`, `getOwnFilesFolder()`), hashed, and added once ready
  (`hasEditsWaitingForFiles()`); recordings go there too, their tracks' locks are held
  while they record, and the takes become clips once hashed. A plugin's state (other than
  parameters) is written into the project, as a transaction that is not undoable, a second
  after it settles, only by whoever holds its track (who keeps the lock meanwhile; saving
  stores only those); another participant's state reaches this copy's plugin
  (`setExtraState()`). A change in a plugin's editor on a track someone else holds goes
  back to the project's value. Clip lengths are never filled in later in co-op. A file that
  arrives loads again (`fileArrived()`). `CoopSession` (owned by the app or a test) is the
  `Collaboration`: `host()` saves the open project into a folder of its own, copies every
  file from elsewhere into `Audio/1`, reopens it there (the original untouched) and opens
  the session; `join()` starts from an empty project the session's replaces; `rejoin()`
  comes back with `.coop/session.json` (server, session, participant, token; readable by
  its owner only); `leave()`. `update()` (before `Session::update()`) runs the client,
  passes arrived files on, starts the transport for `TransportStart`s when following
  (`streamSampleHeardAt()`, else at once), sends presence with the playhead, names plugins
  missing here, and saves the copy every 30 s. Links: `inviteLink()` /
  `parseInvite()` (`micinstation://join?server=host:port&key=<fingerprint>&code=...`),
  `serverLink()` / `parseServerLink()` (`micinstation://server?...&host=<host key>`),
  `tlsLinks()`. Tests (`tests/controller/CoopSessionTests.cpp`) run real Sessions and
  engines on the simulated network: hosting and joining with files, locks and undo,
  imports, a recording with a simulated sound card, presence, plugin states with the VST3
  test plugin and a computer without it, rejoining after a restart, and the audio thread
  never allocating while changes arrive; one runs two copies over real TLS links through a
  real `TlsServer` and `server::Server` on the loopback, with the wall clock.
- Audio files: `engine::io::SourcePool` opens each file once however many clips use
  it, on worker threads, as a streamed source (`io::DiskStreamer`, below) and reads it
  through once for its waveform; finished loads are applied when the owner calls
  `collectFinishedLoads()`. Clips read audio only through `engine::AudioSource::read()`
  (real-time safe; `StreamingAudioSource` in the app, `MemoryAudioSource` in tests)
  and `isReady()`. No file is held whole in memory, so there is no length limit.
  `engine::io::loadAudioFile()` still decodes a whole file (tests compare against it),
  converting with `engine::dsp::resample()` (offline windowed sinc; `dsp::Resampling`
  also converts a block at a time, identically).
- Engine threading: UI commands go through an `SpscQueue` and apply at the next
  block. A new `Arrangement` (with its `MixState`) arrives through one atomic pointer
  exchange (`Engine::setArrangement()`); if it changes what a track plays
  (`layoutHash`, per track too) while the transport runs, that track's clips
  crossfade from old to new over 5 ms before its effects (which both arrangements
  share and which run once), one change at a time; tracks that are gone fade out
  over the same time whenever they may be heard; otherwise it simply applies. Replaced snapshots go back on a
  second queue and `Engine::collectGarbage()` frees them on the message thread. State
  for the UI is published with relaxed atomics after every block. Blocks larger than
  announced are rendered in pieces; mono devices get the left channel.
- Transport (Phase 2): renders the timeline through `TimelineRenderer` (the engine,
  i.e. the mixer). Its length is the end of the last clip; stop and the end of the
  timeline go back to the return position (where playback last started from stopped,
  or the last seek); stop while stopped goes to 0.
- Mixing (Phase 2): the message thread builds an immutable `engine::Arrangement`
  (tracks with target gains and their audible `ClipSegment`s, sorted and disjoint;
  master gain; length; loop region; the sources it reads, kept alive by
  `shared_ptr`). `flattenClips()` resolves overlaps (the clip on top hides what it
  covers) and puts 5 ms fades on cut edges only. `engine::Mixer::render()` is the
  one mixing function, for playback and export: per track it reads the segments,
  applies fades and the ramped L/R gains (`dsp::GainRamp`, 20 ms, each gain computed
  from the ramp start), meters the track, and adds it to the mix (plain adds, no
  fused multiply-add); then the master gain. The result is bit-identical however the
  timeline is cut into blocks (tested). `MixState` holds the ramps of one
  arrangement; `continueFrom()` carries them over by track id. Pan law:
  `dsp::panGains()`, constant power compensated to 0 dB in the centre.
- Monitoring (Phase 3): a track plays either its clips or its input
  (`MixState::TrackGains::timeline` / `input`, crossfaded over 5 ms when it
  switches); the input then goes through the track's gains and meter like the clips.
  `MixContext` tells the mixer about the block: the device inputs (null offline, so
  exports never hear an input), whether the timeline runs, the transport's fade and
  whether automatic monitoring hears inputs now. The transport hands its de-click
  fade to the renderer as a `TimelineFade`, applied to each track's clips only, and
  calls `renderStopped()` while stopped, so monitored inputs are never faded by
  play/stop and are heard while stopped.
- Metronome and count-in (Phase 3): the controller gives each arrangement an
  `engine::BeatGrid` (`controller::TempoBeatGrid`: the tempo map's beat starts
  converted to samples, so the engine never repeats the model's rounding).
  `dsp::Metronome` starts a synthesised click (accented on downbeats) on the exact
  sample of each beat while playing with the metronome on; clicks are added after
  the master meter and never exported. `Engine::playWithCountIn()` clicks for the
  count-in length from stopped (the timeline silent, inputs monitored as when
  recording), then starts the transport on the next sample with its usual fade-in.
- Recording pipeline (Phase 3): the audio thread only copies samples into a
  `rt::AudioFifo` per recorded file (lock-free, one producer and one consumer, a
  whole block or nothing, 10 s of audio); `io::RecordingWriter` empties the FIFOs on
  its own thread into WAV files at the device rate (16/24-bit rounded and clipped,
  no dither, or 32-bit float), rewrites their headers every second (readable after
  a crash), builds their waveforms as they grow (`WaveformPeaks::Builder`) and
  checks the free disk space. A full FIFO refuses the block (the producer knows
  which samples were lost); a refused write or less than 10 s of disk left is
  reported as a `Problem`. Tests replace the disk with a `RecordingSink`.
- Recording in the engine (Phase 3): `Engine::startRecording(RecordingSetup)` (the
  targets' input channels and FIFOs, start position, count-in, latency, punch
  range) goes through the command queue, so it keeps its order with stop and play;
  it starts as soon as the transport is silent and the audio at its start is loaded,
  and a stop before that cancels it. `engine::Recorder` works in
  stream indices (samples since the engine started): the recording runs from s0
  (count-in or playback start, timeline `firstPosition`) to s1 (stop); what was
  played at s comes back at s + latency, so it captures inputs [s0 + latency,
  s1 + latency) and sample k belongs at `firstPosition + k`, exactly. While
  recording the transport is linear (no loop, no end, seeks ignored, pause stops);
  automatic monitoring follows the punch range to the sample. A FIFO without room
  ends the capture for all targets (overrun); a device restart interrupts it.
  `RecordingStatus` reports it all.
- Export: `engine::OfflineRenderer` drives the same `Mixer` faster than real time;
  `engine::io::bounceToWav()` writes a stereo WAV (16/24-bit integer with
  `quantise()` = round(x·2^(bits−1)) clipped, optional seeded TPDF dither, or 32-bit
  float) to a temporary file that replaces the target only when complete; progress
  callback, cancellable, reports the peak. Tested: the export equals real-time
  playback bit for bit after the transport's fade-in, for any device block size.
  An export at another sample rate renders an arrangement built at that rate.
- Effects (Phase 4): `engine::fx::Effect` is the one interface for built-in effects
  and, later, plugin adapters: a description (type, name, `ParameterInfo`s with
  stable ids, ranges, linear or logarithmic scales, choices), `prepare()` on the
  message thread, `reset()` and `process()` noexcept on the audio thread, latency,
  tail length and opaque extra state. The host owns the parameter values: each block
  an effect gets `ParameterValues`, per parameter one value or a value per sample.
  `fx::EffectInstance` is the host around one effect: 20 ms ramps in the normalised
  domain (choices jump), automation values taken exactly, a 10 ms dry/wet crossfade
  when added, removed or bypassed (a bypassed effect is not processed and restarts
  clean), the dry signal delayed by the latency (`dsp::DelayLine`), and a guard that
  resets and silences an effect producing NaN or infinity (`hasFailed()`). The audio
  and export threads run with denormals flushed to zero (`juce::ScopedNoDenormals`;
  Accelerate's vector operations on macOS ignore the mode, the effects' own code
  does not).
- Insert chains (Phase 4): an `EffectChain` of `ChainSlot`s (a shared
  `EffectInstance`, the normalised parameter values, enabled, revival) on every
  track, before its fader, and on the master, after the master fader. The
  instances persist across arrangements, never twice in one. Effects run whenever
  the mixer renders, also while stopped, so tails ring on; a silent track without
  effects is still skipped. With empty chains, bypassed effects or exact unity
  gains the mix equals Phase 3 bit for bit: tests compare it with a frozen copy of
  the v0.3.0 mixer (`tests/support/Phase3Mixer`).
- Buses and sends (Phase 4): `ArrangementBus` (id, gains, inserts, meter) sums the
  sends it gets (`ArrangementSend`: id, bus id and index, gain, pre- or post-fader)
  through its effects and its fader into the mix, before the master gain. Pre-fader
  sends tap after the track's inserts, post-fader ones after its volume and pan;
  send and bus gains ramp like faders and carry over by id (`MixState`, which also
  holds the buses' summing buffer; longer stretches are mixed in pieces). A track
  with only a pre-fader send is rendered even with its fader down.
- Groups (Phase 13): a bus may be a group (`model::Bus::isGroup()`), which tracks go
  into instead of the master (`Track::getOutput()`); sends go to aux buses only. In the
  engine a grouped track has `toMix` off and a post-fader send at unity to its group, its
  id `ArrangementSend::outputSendId()`, so buses, delay compensation and stems (a group's
  stem is its bus's) work unchanged. Moving a track between outputs crossfades over 20 ms
  (`TrackGains::mix`). `Project::isTrackAudible()` includes the group's mute and solo.
- Sidechain (Phase 13): an effect with `takesSidechain` (the compressor) names a key
  track (`model::Effect::getSidechain()`, `ChainSlot::sidechain`). `MixState` renders keys
  before what they key (a key closing a circle is left out), copies each key after its
  inserts into `keyInputs` (silent when the track or its group is muted), and at the keyed
  slot delays whichever of audio and key is early (`MixState::Key`); that audio delay counts
  as chain latency. Key tracks render even when unheard, and stay, unheard, in the stems of
  what they key.
- Latency compensation (Phase 4): `MixState::startingAt()` works out each track's
  insert latency L(t), what each bus aligns its sends to (its slowest sender,
  A(b)), and where all tracks and buses meet (M); sends are delayed by A(b) - L(t),
  tracks by M - L(t), buses by M - A(b) - L(b), through `dsp::DelayLine`s carried
  over by id (`adopt()` swaps their memory, no allocation). The output lags the
  timeline read by `latency` = M + the master's insert latency. Bypassed effects
  keep their latency. A `TimelineHistory` records what the engine read at each
  stream index, so what is heard is known: the playhead shows it, the metronome and
  the count-in click on it, recordings add the latency to their own, and
  `OfflineRenderer` reads that far ahead and drops what comes out first (export
  sample k is timeline position start + k). A change that moves audio in time
  (`MixState::movesAudioFrom()`: the total latency, or a latency or delay of a path
  both arrangements have) while anything may be heard dips the output: 5 ms fade
  out, silence while the new delays fill, 5 ms fade in. Tracks with delays run on
  while stopped so the delayed audio still comes out.
- Automation in the engine (Phase 4): `engine::AutomationCurve` (points in
  samples with a normalised value and a bend; straight or bent segments, steps,
  flat before the first and after the last point) is a pure function of the
  position. Tracks and buses carry a `GainAutomation` (volume and pan curves),
  sends a level curve, the arrangement a master curve, chain slots a curve per
  parameter; volumes and send levels are fader positions (`dsp::faderGain()`, even
  in dB from -60 to +6). The mixer reads each curve at the timeline position of the
  audio where it applies (`MixContext::history`): a fader after effects of latency
  L reads what was read L samples ago, through loops and seeks. Automation that
  starts is reached over 20 ms from the fixed gains (or the parameter's ramp),
  which keep moving underneath; when it stops they ramp on from its last value.
- Built-in effects (Phase 4), in `engine/fx/`: `Equaliser` (eight bands: high-pass,
  low shelf, four bells, high shelf, low-pass, and an output gain; trapezoidal SVF
  sections in double, the Audio EQ Cookbook's bells and shelves and Butterworth
  passes of 6 to 48 dB/oct; `magnitude()` is the exact response for the UI's curve;
  band switches and slopes crossfade over 10 ms; silence in with filters at rest
  skips the work; filter states below 1e-20 are set to zero sample by sample, or
  flushing denormals leaves them flipping sign for ever). `Compressor` (Giannoulis et al.: linked peak level in dB, static
  curve with threshold, ratio and a quadratic knee, smoothed in dB with attack and
  release time constants, makeup, mix; `staticCurve()` for the UI). `Limiter`
  (1.5 ms lookahead = its latency; the lowest required gain over the lookahead,
  released exponentially, averaged over the lookahead, so every output sample is
  under the ceiling by construction; a final clip only catches rounding). Both
  report their gain reduction to the UI through a `GainReductionMeter`. `Delay`
  (whole-sample delay up to 4 s, in ms or a synced note at the block's tempo;
  feedback at most 95 % through one-pole low/high cuts that never amplify, off at
  the ends of their ranges; ping-pong; a new time crossfades between two taps over
  50 ms, one change at a time). `Reverb` (pre-delay, four allpass diffusers, a
  16-line feedback delay network with a Hadamard matrix and per-line gains
  10^(-3 d / (T60 rate)), so it loses 60 dB in the decay time; one-pole damping
  with unity gain at DC; half the lines slowly modulated; fractional lengths read
  through allpass interpolation, which loses nothing; size glides the lengths;
  width, low/high cut, mix). Its tests measure T30 on Schroeder's energy decay
  curve. Tests run effects through `tests/support/EffectRunner.h` and
  compare measured responses with formulas written independently of the code.
- MIDI events and instruments (Phase 6): `engine::midi::Event` (sample offset,
  note-on/off with note id, channel, key, velocity 0..1; controller, pitch bend,
  channel pressure normalised; exact to MIDI 1.0's 7 and 14 bits), sorted per sample
  as note-offs, controllers, note-ons (`comesBefore()`). `midi::EventBuffer` (fixed
  capacity, insertion sort, only note-offs may use its second half so they always
  fit) and `midi::HeldNotes` (notes started and not ended, matched by note id or the
  oldest on the key). An instrument is an `fx::Effect` whose description says
  `isInstrument`; it gets `ProcessBlock::events`. `EffectInstance` hands an
  instrument the events of each piece at their samples, passes a note-off only for
  a note it gave it, refuses note-ons while 256 are held, ends every held note at
  once when the instrument is switched off (bypass, removal) and forgets them when
  it fails.
- Plugins in the engine (Phase 7): `engine::plugins::PluginEffect` is an `fx::Effect`
  over JUCE's `AudioPluginInstance`, so chains, sends, bypass, delay compensation,
  automation, MIDI, the NaN guard and Panic come from `EffectInstance` and the mixer.
  `create()` sets up the layout (`setUpStereoLayout()`; an effect's second input
  bus is its sidechain, stereo or else mono, and without a key hears its own input); a mono input gets (L+R)/2,
  a mono output both channels, an instrument adds its sound (silence in). MIDI
  reaches the plugin on its samples as MIDI 1.0 bytes, from a `MidiBuffer` sized in
  `prepare()`. Its parameters are described normalised 0..1, not smoothed
  (`ParameterInfo::smoothed`, so `EffectInstance` makes them jump): the user's
  changes reach the plugin from the message thread (`setParameter()`); the audio
  thread sends only automation, cutting each call at the block's breakpoints
  (`ProcessBlock::breakpoints`: curve points and timeline jumps, found by
  `Mixer::findBreakpoints()`) and, while values move, every 32 samples of the
  timeline (`automationGrid`), so a step lands on its sample and the result does not
  depend on the blocks. `prepare()` runs one short block of silence (LV2 reports its
  latency from a port once run) before reading the latency. What the plugin changes
  itself (parameters with their gestures, latency, other state) is noted in atomics
  from whatever thread it calls back on and taken on the message thread
  (`takeParameterReports()`, `takeLatencyChanged()`, `takeStateChanged()`); changes
  the host makes, state restores and preparing are not reported. The play head gives
  tempo, metre, position and transport per call; `takeLoad()` the time each call takes
  against the block's duration (average over about a second, peak, overruns). Every
  call into the plugin on the audio thread runs inside `rt::ForeignCode`, which the
  tests' heap counter skips and which switches RealtimeSanitizer off: our code
  around it is still checked.
- MIDI tracks in the engine (Phase 6): an `ArrangementTrack` with `playsNotes` has
  `ArrangementNote`s (start and end samples, key, channel, velocity, an identity that
  survives rebuilds), sorted by start, and `ControllerLane`s (steps; rest values
  from `midi::restValue()`: pitch bend centred, CC7 and CC11 full, the rest 0); its
  instrument is the first slot of its inserts, so effects, sends, automation and
  delay compensation work as for audio. `NotePlayback` (one per MIDI track in
  `MixState`, carried over by `adopt()`) turns each stretch into events: a stretch
  that does not continue the last ends every note and chases the controllers (after
  first returning moved ones to rest, so a sustain pedal releases the ended notes);
  notes are not restarted; a key struck again is ended first; `stop()` ends notes and
  rests controllers (stop, pause, any fade-out, a vanishing track). A new arrangement
  keeps notes whose identity and start are still there, with their new end, and ends
  the others at once. The transport's fade does not apply to instruments. The mixer
  hands the sorted events to slot 0.
- Live MIDI in the engine (Phase 6): `AudioDeviceHost` (a `juce::MidiInputCallback`)
  hands each device message, with JUCE's time stamp and a device index
  (`getMidiDeviceIndex()`, by identifier hash, lock-free), to `Engine::pushMidi()`: an
  SPSC queue (JUCE serialises its MIDI callbacks). The host stamps every audio block
  with `midi::hostSeconds()` (`AudioInputs::time`); the engine places a message at the
  block start + (its time - the block's) + one block, so live MIDI keeps its rhythm a
  block late, without jitter. `Engine::startPreview()`/`stopPreview()` queue the piano
  roll's notes for a track (at the next block's start), `stopAllPreviews()` ends a
  track's or every track's, and stop and pause end them all (an "all notes off" preview
  event, `LiveEvent::everyTrack`). The block's `midi::LiveEvent`s reach the mixer in
  `MixContext::live`; a MIDI track hears devices through `midi::InputFilter` (device,
  channel) while monitoring is on, or automatic and armed, and its previews while it is
  heard (`ArrangementTrack::heard`: not muted, no other track soloed);
  `midi::LiveNotes` gives live notes ids of their own and ends them (and rests the
  controllers they moved) when the track stops listening, goes away, or blocks were
  skipped (`MixContext::liveRestarts`), and on "all notes off" or "all sound off"
  (which go no further). A note that ends on the sample it starts is never played
  (`EventBuffer::removeNoteOn()`, also in `HeldNotes::releaseAll()`): sorted, its
  note-off would come first and the note would hang; `EffectInstance` also drops a
  note-on whose note-off it refused on that sample. `Engine::panic()` (a transport
  command, so in order with stop and play) makes every track forget the notes it holds
  (`MixState::forgetNotes()`) and every instrument stop its voices
  (`EffectInstance::panic()`, `Effect::panic()`: reset() by default, a plugin adapter
  adds the format's all notes off and all sound off); the transport goes on and
  effects' tails ring on. Tests play a keyboard with
  `SimulatedDevice::playMidi()` on a simulated clock (`AudioDeviceHost::setClock()`).
- MIDI recording in the engine (Phase 6): `RecordingSetup::midiTargets` (track,
  `midi::InputFilter`), a `MidiRecordingQueue` (SPSC to the message thread, on the
  heap) and `midiLatency` (the device's output latency). As the engine drains live
  MIDI it hands each event, with the stream index it happened at, to
  `Recorder::captureMidi()`: what was heard then left the engine `midiLatency`
  earlier, so the event belongs at firstPosition + (s - midiLatency - s0), s0 being
  where the recording is heard to start (effect latency included), count-in
  included, until the heard stop. The recording completes once messages stamped
  before the stop are in; a full queue is reported (`midiOverrun`).
- Synth (Phase 6), `engine/fx/Synth`: two oscillators read from
  `dsp::BandLimitedWaves` (sine, triangle and saw tables for every third of an octave
  of harmonic counts up to 4096, built once for the app by inverse FFT
  (`dsp::fft`), at least eight samples per cycle of the top harmonic, cubic Hermite
  reads; an oscillator crossfades the two tables whose harmonics all stay under 0.45
  of the rate; a pulse is the difference of two saws), noise (xorshift, seeded per
  note: deterministic), a trapezoidal SVF (LP12, LP24 = a second Butterworth stage,
  BP, HP; Q 0.5 to 20, g interpolated per sample) whose resonance is kept in check
  in the low- and high-passes: the input is turned down by a quarter of the 12 dB
  low-pass's peak in dB (none up to Q 1/sqrt 2, 6.5 dB at Q 20), and the resonant
  stage's band-pass state is exactly linear up to 0.7, then bends softly towards 1.4
  (the band-pass, unity at its centre, stays linear), `dsp::Envelope` ADSR (attack a
  line at the 0-to-1 slope, decay and release 60 dB in their times, end at -100 dB),
  a global LFO (free or a note value at the tempo), glide, poly/mono/legato.
  Everything moves per sample or on a 16-sample grid counted from reset(), so the
  output never depends on the host's blocks (tested bit for bit). 32 voices plus 4
  spare ones that fade stolen notes out over 3 ms; a key struck again takes its
  voice; sustain, pitch bend (range a parameter), mod wheel (vibrato), CC7 and CC11
  (gain (cc7 cc11)^2, glided). Parameters carry a `group` (the editor's sections).
  Tests: tuning of every key to 0.1 cent at 44.1, 48 and 96 kHz, the strongest
  non-harmonic component below -80 dB (measured about -94) up to C8 at 44.1 and
  48 kHz (`strongestNonHarmonicDecibels()`, which sees a naive saw's aliasing),
  envelope times, stealing without allocation, export equal to playback, a single
  voice at full resonance under 0 dBFS on every key in every filter type (a louder
  sound under +3 dB), and the resonance still standing out at the cutoff.
- Samplers (Phase 6): `engine::Sample` is a sound whole in memory at the device rate
  with band-limited levels (level m at a 2^m-th of the rate, by `dsp::resample()`).
  `EffectDescription::sampleSlots` names the files an instrument plays; `ChainSlot::
  samples` (kept alive by the arrangement) reach it as `ProcessBlock::samples`; a
  pointer that changes means the old sample may be gone, so its voices stop at once.
  `fx::SampleInstrument` (shared by `Sampler` and the drum sampler) plays zones: speed
  2^(semitones/12) read with `dsp::SincInterpolator` (8-point Blackman-windowed sinc,
  1024 phases) from the level that keeps it at most 1, forward loops crossfading into
  what precedes the loop start (a continuous seam), ping-pong, ADSR, one-shot,
  choke groups, 32 voices + 4 spare for 3 ms steal fades, sustain, bend, CC7/CC11; a
  16-sample control grid (at a tick the parameters are read before the events of
  that sample). `Sampler`: one "sample" over the keyboard (root key, C3 =
  60, `fx::keyName()`), transpose, fine, start, loop, envelope. `controller::
  SampleCache` loads instrument files on worker threads at the device rate (again at a
  new rate); `Session::setInstrumentFile()` (undoable), `getSamples()`; the builder's
  `SampleLookup`; `ExportJob` loads them at the export rate. `DrumSampler` ("drums"):
  16 pads ("pad1".."pad16") on keys 36 to 51 (General MIDI), each with a key, level,
  pan, tune, decay (sustain 0, one-shot) and choke group (hi-hats 42, 44, 46 in
  group 1); a pad hit again fades its last hit out over 3 ms.
- Meters and waveforms: the engine measures its output with `dsp::PeakLevelMeter`
  (one reader takes the peak since its last read); `dsp::MeterBallistics` turns
  readings into what a meter shows (time-based, so refresh-rate independent);
  `dsp::WaveformPeaks` keeps min/max per 256-sample bucket. All three are UI-agnostic.
- Project model: `model::Project` / `Track` / `Clip` are typed handles onto a
  `juce::ValueTree`. `model::ProjectFile` maps it explicitly to JSON (`.micin`; projects
  saved before the rename have `.dawproject`, which `model::isProjectFile()` accepts and
  `withProjectFileExtension()` keeps when they are saved again; LF, UTF-8) with
  `"formatVersion"`.
  - Tracks hold mixer settings (volume as linear gain 0 to +6 dB, pan -1 to 1, mute,
    solo) and clips in stacking order (last = on top). `Project::isTrackAudible()`
    is the one place with the mute/solo rule. A clip is a file, a timeline position,
    an offset into the file and a length (unknown until the file is read, for
    migrated projects: `Clip::resolveLength()`).
  - Tracks and clips have ids, unique across both, computed as the largest id in
    the project + 1 (no hidden counter; see `model/src/ObjectIds.h`).
  - Undo: setters that take a `juce::UndoManager*` are undoable; the others (loop
    on/off, snap, grid, length resolution, arming, metronome, count-in, punch,
    recording format) deliberately are not. The caller groups changes into
    transactions.
  - Recording (format version 3): each track has an input (`TrackInput`: none, or a
    device channel, mono or a stereo pair 1+2, 3+4, ...; stored counting from 1),
    a `MonitoringMode` (off / auto / on) and an arm state; the project has the
    metronome (on/off, volume), count-in (on/off, 1 or 2 bars), punch on/off and
    the recording bit depth (16, 24 or 32 float).
  - Effects and automation (format version 4): a project's children are its tracks
    then the `Buses` and `Master` containers; a track's are its clips then
    `Effects`, `Sends` and `Automation` (containers last, so track and clip
    indices are unchanged; `detail::countLeading()`). `model::EffectList` /
    `Effect` (type, bypass, parameter values by id at a float's precision so files
    hold them exactly, extra state in standard Base64), `Send` (bus id, level,
    pre-fader; one per bus), `Bus` (name, volume, pan, mute, effects, automation),
    `Automation` (mode read/off, not undoable; one `AutomationLane` per
    `AutomationTarget`: "volume", "pan", "send:<id>", "effect:<id>:<parameter>")
    with points (ticks, normalised value, bend) kept sorted. Removing an effect,
    a send or a bus removes what refers to it; on load, sends and lanes whose
    targets are missing are left out.
  - MIDI (format version 5): every track has a kind, "audio" or "midi"
    (`TrackKind`, fixed when made; version 4 tracks and clips migrate to audio). A
    MIDI track has a `MidiInput` (device name or every device, channel or every
    channel), the channel its notes have in MIDI files, and an instrument
    (`Track::getInstrument()`, an `Effect` in an `Instrument` container after the
    clips; `setInstrument()` gives a new id and removes the old one's lanes). A MIDI
    clip is a `Clip` with `isMidi()`, a name, and always a length; `MidiClip` gives
    its `Note`s (id unique in the clip, start relative to the content, length, key,
    velocity 1..127, MIDI 1.0 values) and `ControllerEvent`s (`ControllerType`: CC by
    number, pitch bend 0..16383, aftertouch; `restValue()`), each list kept whole in
    one binary property and replaced by every edit, so an edit is one undo step and
    thousands of notes stay cheap. `Track::addCopyOf()` duplicates a clip.
    `Effect::getFiles()` / `setFile()`: files an instrument plays (a sampler's), by
    key, stored relative to the project like audio. The grid has 1/64 and triplets
    (1/4T to 1/32T); the automatic grid goes down to 1/64.
  - Plugins (format version 6): an effect (or instrument) of type "plugin"
    (`model::pluginEffectType`) has a `PluginReference` (`Effect::getPlugin()`, a
    `Plugin` child; JSON "plugin": format, uniqueId, name, manufacturer, version,
    category, identifier (where it was when saved, a hint), instrument), its state in
    "data" (the extra state, standard Base64) and its parameters by the plugin's
    parameter ids, normalised. Its automation lanes are kept whether or not the plugin
    is installed. Version 5 projects migrate unchanged.
- Timeline time (Phase 2): positions and lengths in the model are `model::Ticks`,
  integers at 282,240,000 per second, a number every common sample rate divides, so
  sample positions at any of them are exact and the project has no sample rate of its
  own. `model::TempoMap` (one tempo in quarter notes per minute and one metre per
  project) converts to bars and beats, rounding each bar and beat start to a tick
  once; `model::Grid` gives grid lines (restarting at every bar line) and snapping.
  The engine never sees ticks: they become samples when the arrangement is built.

- Controller (Phase 2): `controller::Session` owns the open project, its
  `juce::UndoManager` (gestures group a drag into one step), a `SourcePool` at the
  device rate, and the per-track meters; it listens to the project's ValueTree and,
  at the next `update()` (UI timer), rebuilds the arrangement with
  `buildArrangement()` and hands it to the engine. Lengths learnt from loaded files
  fill in unknown clip lengths without counting as edits. `TimelineViewport` holds
  zoom/scroll and pixel↔tick conversion, `timeRulerMarks()` / `barRulerMarks()`
  the rulers; `ClipEditing.h` the move/trim rules with `Snapper`. `ExportJob` copies
  the project on the message thread and exports on another, loading files at the
  export rate when it differs from the device's.
- Effects in the controller (Phase 4): `buildArrangement()` turns chains (values
  normalised in the effect's parameter order, bypass, automation curves in read
  mode), buses (muted: gain 0), sends (none from a track that is not heard) and
  the master chain into the arrangement; without an `EffectLookup` every effect
  gets a fresh instance (exports). `controller::EffectInstances` keeps one engine
  instance per model effect across rebuilds, and gives a new one (fading in) to an
  effect that is new, changed type, moved (`markMoved()`, or found out of order)
  or after a rate change. `FadeOutKeeper` keeps removed effects (switched off),
  sends and buses (gain 0) in the arrangement for 150 ms so they fade out.
  `Session` edits effects (`ChainOwner`: track, bus or master), buses and sends
  with undo; delay and reverb start fully wet on a bus; while recording, edits
  that would change the latency are refused (`takeEditProblem()`).
- Plugins in the controller (Phase 7): `controller::PluginLoader` instantiates plugins
  (JUCE's formats with editors in the app, `formatsWithoutEditors()` in tests; at
  once, or through the message loop for AUv3). `PluginInstances` gives each model
  effect of type "plugin" its plugin: found in the catalogue by its reference
  (format and id, else format, name and maker), loaded, given the model's state and
  then its parameters (after preparing: LV2 resets its ports then), and hosted through
  an `engine::plugins::PluginSlot`. A slot can be detached (`detach()`: an atomic
  handshake with the audio thread, which then leaves the plugin alone), so the same
  plugin moves to a new `EffectInstance` when the rate, its latency (reported by the
  plugin, taken at `update()`; the engine dips the output) or its place in the chain
  changes; `PluginSlot::prepare()` prepares it again only for a new format. A plugin
  loading, missing (not in the catalogue) or failed has no instance: its effect is
  left out of the chain (an effect passes the sound, an instrument is silent) and the
  model keeps its reference, state, parameters and lanes, saved unchanged;
  `Session::pluginsChanged()` (after a scan) looks for them again. `EffectInstances`
  asks `PluginInstances` for plugin effects; a removed plugin is let go, not
  detached, so it fades out with the arrangements that hold it.
- Plugin edits in the session (Phase 7): `addPlugin()` (effects; not while
  recording: its latency is unknown until it loads) and `setInstrumentPlugin()`, one
  undo step each. The generic editor and undo change a plugin's parameters through
  the model: `pushToPlugin()` (the ValueTree listener) sets them in the plugin. What
  the plugin changes itself (`takePluginChanges()` at `update()`) is written to the
  model without coming back: one undo step per gesture in its editor, or per run of
  changes half a second apart at most; parameters that are not automatable (meters)
  are not edits; other changes of its state mark the project unsaved. Removing a
  plugin (effect, instrument, track, bus) first stores its state in the model, not
  undoably, so undo brings it back as it sounded; saving stores every plugin's state.
  Plugins can be kept from loading (`PluginStatus::off`, placeholders until
  `allowPlugin()` / `allowAllPlugins()`): all of a project opened with
  `openProject(file, false)` (File > Open Without Plugins), or those named after a
  crash (`holdBackPlugins()`: `engine::plugins::RunningPlugin` keeps, in two atomics a
  signal handler may read, which plugin runs on the audio thread and which elsewhere,
  "name (format)").
  `ExportJob` gets fresh instances of the plugins from `makeExportPlugins()` (loaded
  at once on the message thread, the state each holds now, prepared offline) and
  names those it could not load (`getMissingPlugins()`).
- MIDI in the controller (Phase 6): `buildArrangement()` puts a MIDI track's
  instrument first in its chain (`EffectLookup` now takes the chain as a list of
  `model::Effect`s, so `EffectInstances` keeps the instrument like any effect: a
  replaced one, with its new id, fades out switched off by `FadeOutKeeper` and ends
  its notes, while the new one gets the events; instruments add to their input) and
  turns its MIDI clips into `ArrangementNote`s and `ControllerLane`s
  (`noteIdentity()` = clip id and note id): a clip plays where clips above leave it
  visible; a note plays if it starts there, cut at the visible part's end (at least
  one sample); controllers start at their value there, step, and rest at the end; a
  track not heard plays no notes. The MIDI input is found by device name through
  `Session::setMidiInputDevices()` (unknown: `InputFilter::noDevice`).
  `Session::startNotePreview()`/`stopNotePreview()` reach the engine (a note-off the
  queue refuses is sent again at the next `update()`); views preview through a
  `controller::NotePreview`, which remembers the track and key it plays and ends the
  note on the next key, on `stop()` (mouse up, another clip, the clip on another
  track) and when destroyed (the view closes). Tests add
  instruments of their own through `SessionOptions::effects` (an `EffectFactory`).
- Automation in the controller (Phase 4): `Session` adds, moves (a drag is one
  gesture), removes and clears points of a target's lane (undoable) and switches
  an owner's mode (not undoable); `getAutomatedValue()` gives a target's value at
  the playhead, which controls show. `AutomationEditing.h` has the value of a lane
  at a position (the engine's own curve, in ticks), point and segment hit tests and
  the bend for dragging a segment.
- Export tail (Phase 4): `BounceSettings::includeTail` (the export dialog's
  "Include tail", on by default) renders on after the end with the timeline silent
  (`OfflineRenderer::setTimelineEnd()`), until the mix has stayed below -96 dBFS for
  1 s or for at most 30 s, and writes it up to its last sound: a mix without
  tails gets nothing more.
- MIDI edits in the controller (Phase 6): `Session` adds MIDI tracks (with
  `defaultInstrument`, "MIDI n"), sets their MIDI input, channel and instrument
  (`setInstrument()`, only instrument types; effects never go in as instruments, nor
  instruments in chains; `findEffect()` also finds instruments, index -1), adds,
  renames, duplicates (`duplicateClips()`: right after themselves, audio clips too)
  and copies clips (never across track kinds, nor moves), and replaces a MIDI clip's
  notes (`setNotes()`, `addNote()`, `removeNotes()`) or one controller type's events,
  each one undo step (a gesture groups a drag; an edit that changes nothing adds
  none).
- Note editing (Phase 6): `NoteEditing.h` holds the piano roll's rules for every UI,
  pure functions on note lists (content ticks) through a `ClipFrame` (content to
  timeline): `quantised()` (grid on the timeline, strength, ends with at least one
  step), `transposed()` (refused off the keyboard), `movedNotes()` (the grabbed note
  snaps, the selection follows, copies get new ids), `resizedEnds()`/`resizedStarts()`,
  velocities (set, or along a line), `notesIn()` a rectangle, `newNoteAt()` (on the
  line at or before), `hitNote()` (body or edge), and controller lanes
  (`eventsAlongLine()`, `hitControllerEvent()`, `controllerValueAt()`).
  `PianoRollViewport` is a `TimelineViewport` across and the keys up the side.
- MIDI files (Phase 6), `controller/MidiFiles`: `writeMidiFile()` writes what each
  MIDI track plays (clips where heard, notes cut at visible ends and where their key
  is struck again, so no two notes share a key at once; controllers stepping and back
  at rest after each clip) on its channel, named, with the tempo and metre, at 960
  PPQ (type 1: a conductor track then one per track; type 0: one track).
  `readMidiFile()` (JUCE's `MidiFile`, note-offs matched) gives `MidiFileContent`
  parts per track and channel, in beats at the project's tempo (SMPTE files in real
  time), and lists what it left out (tempo and metre changes, program changes,
  polyphonic aftertouch, SysEx, other meta events). `Session::importMidi()` (one undo
  step; an empty project takes the file's tempo and metre first; channel 10 gets the
  drum sampler; one clip per part to the next bar line) and `exportMidi()`. Tests:
  export, read, write again gives the same bytes (types 0 and 1, tempos 120 and
  123.4); a 480 PPQ file from elsewhere survives a round trip at 960.
- Plugin catalogue (Phase 7): `controller::PluginCatalogue` holds what the scanner
  found (`PluginInfo`: JUCE's `PluginDescription`, and why the app cannot host it, if
  so), per scanned item (`ScanItem`: a VST3 bundle, an AU component's identifier, an
  LV2 URI), the blacklist (`ScanFailure`: crashed, timed out, no plugins, failed to
  load), the custom folders per format (searched after the formats' defaults) and
  the favourites (`PluginKey`: format and JUCE's unique id, the same on every
  machine). `planScan()` makes scanning incremental: new items, items their format
  says changed (`pluginNeedsRescanning()`) and, with "everything", all items but the
  blacklisted ones; items gone are forgotten; a blacklisted file that changed gets
  another chance. `search()` (words in name, manufacturer, category or format; formats,
  effects or instruments, manufacturer, favourites) feeds the browser. Saved as JSON
  (`saveTo()` through a temporary file; reading never fails). Nothing here loads a
  plugin.
- Plugin scanning (Phase 7): `controller::PluginScanner` runs the scanner program
  (`app/scanner`, "DAW Plugin Scanner" next to the app's executable, inside the bundle
  on macOS) once per item, 4 at once, on a thread of its own. The program is a JUCE
  application without windows (some plugins need the platform's GUI and its event
  loop when they load; AUv3 answers later) that runs `runScannerProcess()`:
  `scanItem()` lists the item's plugins with JUCE's headless formats (for LV2 after
  reading the folders it is given), instantiates each once, sets up its layout
  (`engine::plugins::setUpStereoLayout()`: main buses, and an effect's second input as its
  sidechain; stereo in and out, else
  mono in and stereo out, else mono; instruments without input first; MIDI effects
  and more than two channels refused) and writes the outcome as JSON into a result
  file of its own, last with "complete": true. A process that ends without it
  crashed (the program ends at once, code 70, on a crash, so no crash report or
  dialog appears), one still running after 30 s is killed (a hang); both go to the
  blacklist. `controller::PluginLibrary` ties the catalogue (in its file) and the
  scanner: `scan()` queues what `planScan()` finds new or changed, `retry()` one
  blacklisted item, `update()` (UI timer) files the results and saves.
- Recording in the controller (Phase 3): `Session::record()` records every armed
  track with an input from the playhead (count-in, punch range, latency = device
  input + output latency + manual offset) through `controller::RecordingController`,
  which names the files (`Audio/<track> <n>.wav` next to the saved project, never
  overwriting), runs the writer, stops on problems (overrun, nearly full disk, a
  refused write, the device stopping) and reports a `RecordingOutcome`. At the
  `Session::update()` after the files are complete, the takes become clips in one
  undo step ("Record"), trimmed to what is kept (from the start or punch in to the
  stop or punch out); the files keep the rest as handles. Undo keeps the files;
  `discardRecording()` deletes them. Save As to another folder copies the project's
  recordings into the new `Audio/` folder.
- MIDI recording in the controller (Phase 6): `Session::record()` records every armed
  MIDI track (its MIDI input as an `InputFilter`, `midiLatency` = the device's
  output latency) with the armed audio tracks; MIDI alone needs no saved project, no
  microphone permission (arming a MIDI track never asks) and no disk space.
  `RecordingController` drains the MIDI queue each update (no writer without audio
  tracks; `getLiveMidiTakes()` for drawing) and reports `RecordedMidiTake`s;
  `midiTakeContent()` pairs each note-on with the next note-off of its key and
  channel (notes held at the stop end there), keeps controllers as MIDI 1.0 values,
  in ticks from the count-in's start. The clips (named after the track) show what
  the recording kept and hold the rest as handles; a take with nothing in it adds no
  clip; all clips, audio and MIDI, are one "Record" step. `AudioDeviceHost::
  openMidiInputs()` listens to every MIDI input (JUCE's `MidiDeviceListConnection`
  for devices plugged in later) except those switched off, which the app keeps in
  the user settings ("midiInputsOff") and hands to the session by name.
- Crash recovery (Phase 3): the session keeps a `RecordingJournal`
  (`Audio/.recording-journal.json`) of the recordings its saved file does not have
  yet: written when a recording starts (end unknown) and when it ends, removed on
  save and when the project is left on purpose. Opening a project with a journal
  offers its recordings whose files exist and no clip uses
  (`getRecoverableRecordings()`); `recoverRecordings()` repairs them with
  `engine::io::repairWav()` (header lengths from the file size, whole frames,
  RIFF to RF64 when needed) and adds them as clips in one undo step.
- Latency measurement (Phase 3): `Session::measureLatency(output, input)` hands the
  engine a `LatencyTest` (the output carries only `dsp::LatencyProbe`'s signal:
  five pseudo-random noise bursts, each followed by 0.5 s of silence; no playback,
  no monitoring, so a cable cannot feed back) and the input is captured from the
  same sample. `controller::LatencyMeasurement` cross-correlates each burst's window
  (FFT, message thread), requires a clear peak and the bursts to agree within a
  sample, and gives the offset = measured round trip - reported latency.
- Disk streaming (Phase 3): `io::DiskStreamer` opens files as
  `io::StreamingAudioSource`s whose samples live in blocks of 32,768 samples per
  channel within a memory budget (512 MB; least recently needed blocks go first).
  The read-ahead thread loads what the plan (`setPlan()`: the arrangement's segments)
  plays near the playhead (`followPlayhead()`): 3 s ahead, the loop start, a second
  from where a stopped transport would start. `read()` copies loaded blocks only; a
  missing one gives silence, a counted dropout and `false`, never a wait (except in
  synchronous mode, for offline rendering). Files at another rate are converted
  while loading with `dsp::Resampling`, the same code `dsp::resample()` uses, so
  streamed audio equals the in-memory conversion to the bit. A dropped block is
  reused only once the engine's `RenderClock` shows the audio block that could read
  it is over.
- Streaming everywhere (Phase 3): the session's pool streams with a read-ahead
  thread that follows the engine's playhead (and the last seek target, loaded
  first); its plan is the arrangement playing. Playback that would start, or jump,
  onto audio not loaded yet waits for it (up to 2 s, then plays with dropouts):
  `Engine::isWaitingForData()`, reported as playing. A new arrangement while playing
  goes to the engine once its audio at the playhead is loaded (up to 0.5 s); the
  plan covers both meanwhile. Exports stream their own files synchronously (the
  export thread may wait for the disk). `Session::takeDropouts()` counts missing
  audio for the UI. Tests use `SessionOptions{DiskStreamer::Mode::manual}`: the
  read-ahead runs in `update()`, between audio blocks, deterministically.
- Audio I/O: `engine::io::AudioDeviceHost` owns JUCE's `AudioDeviceManager` and
  forwards the device callback to `Engine::process(inputs, output)` (stereo output;
  extra outputs cleared). Inputs reach the engine as `AudioInputs`, indexed by the
  device's channel number (JUCE packs the active ones; the host unpacks them), up to
  64; `dsp::InputMeters` measures every input channel before any processing.
- Desktop UI (`ui/desktop`): views over a `controller::Session`; every edit goes
  through it. `MainComponent` (transport bar, `ArrangeView`, master meter) refreshes
  at 60 Hz and handles the commands (menus and shortcuts, JUCE's
  ApplicationCommandManager). `ArrangeView` = `TimelineRuler` + `TrackHeaderList` +
  `TrackLanes` (drawing and clip mouse editing), sharing an `ArrangeState` (session,
  `TimelineViewport`, selection). `MixerView` has a strip per track and the master
  (faders in dB, −∞ to +6; a drag is one undo gesture). `ExportDialog` runs an
  `ExportJob` in a `ThreadWithProgressWindow`. New/Open/Quit offer to save unsaved
  changes first (`MainComponent::askToSaveChanges()`). Views redraw when
  `Session::getRevision()` changes. Peak meters have one reader each: the output
  peaks are taken once per tick and fed to both master meters.
- Desktop mixer (Phase 4): `MixerView` has a strip per track, then per aux bus
  (bluish; double-click the name to rename, right-click to delete), then the
  master. Every strip has its inserts (`EffectSlots`: click to open the editor,
  right-click to bypass, move, remove or reactivate; "+ Effect" adds one); track
  strips their sends (`SendSlots`: drag along a row for the level, double-click for
  0 dB, right-click for pre-fader or remove; "+ Send" to a bus or a new one).
  Faders and knobs whose automation reads follow it and are disabled. Shift+Cmd+T
  adds a bus.
- Effect editors (Phase 4): `EffectEditors` keeps one `EffectEditorWindow` per
  effect (closed when the effect goes): a header (Bypass; a warning with
  Reactivate after NaN or infinity), then `EqualiserView` (the exact response
  curve, a handle per band: drag for frequency and gain, wheel for Q, double-click
  to switch; automated values follow and cannot be changed) with the selected
  band's controls, `CompressorView` (static curve
  with the input level, gain-reduction bar and history; for the limiter only the
  reduction), and `GenericEffectEditor` rows made from `ParameterInfo` (sliders
  over 0..1 in the parameter's scale, menus, switches; automated ones follow and
  are disabled). The export dialog has "Include tail" (on).
- Automation view (Phase 4, A): `ArrangeState` holds whether it is on and each
  owner's chosen target; rows are the tracks, then the buses and the master
  (`numRows()`, `ownerOfRow()`). `TrackLanes` dims the clips and hands its rows to
  `AutomationLanes` (the lane drawn from the engine's own curve in ticks; click to
  add a point at the grid, drag to move, double-click to delete, Alt+drag to bend,
  right-click to clear or switch read/off; each one undo step). Track headers swap
  the recording controls for the target menu and the Read/Off button; buses and
  the master get headers of their own.
- Desktop recording UI (Phase 3): `TrackInputControls` (arm, monitoring cycling
  off/auto/on, the input menu of the device's channels, mono and stereo pairs) sits
  in each track header, with an input meter, and in each mixer strip. The transport
  bar has Rec (R), Click (K, right-click for its volume), Count (Shift+K, right-click
  for 1 or 2 bars), Punch (P) and a status line (count-in, disk time left, warnings
  such as dropouts). Recording a project never saved first asks where to save it;
  Cmd+. discards the recording in progress after a confirmation, and Escape never
  does. While recording, commands that could change or replace the project are off.
  Recordings are drawn as they grow, from the writer's waveform. File > Audio
  Settings (Cmd+,) has JUCE's device selector with inputs and a Recording section
  (file format, the latency the device reports, the manual offset, "Measure with a
  Cable..." opening `LatencyMeasurementDialog`); opening either asks for the inputs.
  Opening a project with recoverable recordings offers Recover / Delete / Not Now.
- `app/AppController` owns the engine, the device host, the session and the window;
  drives `Session::update()` at 60 Hz, passes device sample-rate and latency changes
  to the session, keeps the window title, and stores the chosen device and the
  latency offsets in the user settings (`~/Library/Application
  Support/DAW/DAW.settings` on macOS).
- Microphone permission (Phase 3): `engine::io::MicrophoneAccess` (AVFoundation on
  macOS and iOS, always granted elsewhere). The app opens the device's inputs only
  once it is granted; without it `AudioDeviceHost::initialise()` drops the input
  device from the saved state, so launching never prompts. `AppController` asks the
  first time `Session::needsInputs()` (a track armed, or monitoring always), then
  `AudioDeviceHost::openInputs()`. Denied: `Session::InputAccess::denied`, arming
  and recording refuse with `microphoneDeniedMessage`. The Info.plist carries
  `NSMicrophoneUsageDescription` (JUCE's `MICROPHONE_PERMISSION_*`). The app also
  passes the device's reported latencies to the session and keeps the manual offset
  in the user settings per input/output device pair and sample rate.
  macOS asks for the microphone as soon as an IOProc is created on a device that has
  input streams, in an app with the audio-input entitlement, even for output only (the
  device itself, JUCE's private aggregate of it and Apple's output units alike): an
  interface with inputs made it ask at the first launch. So JUCE is patched on macOS
  (`cmake/patches/juce-coreaudio-output-only.patch`, applied exactly, once, by
  `cmake/ApplyPatch.cmake`; the configure stops if it no longer applies or a build's JUCE
  lacks it; CRLF kept by `.gitattributes`): an output opened without an
  input device goes into a stacked private aggregate (as a Multi-Output Device), which
  has no input streams; with an input device JUCE builds its usual aggregate. Checked
  in the TCC log (`log show --predicate 'process == "tccd"'`): a real request has
  `preflight=no`; opening the output makes none, opening the inputs does.
- Themes (Phase 5): `appearance::Theme` holds everything a UI needs to draw in one
  theme: a colour per `ColourRole` (components ask for roles, never literal colours),
  a font per `FontRole` (family, style, size, tracking, capitals), the shape (corner
  style and sizes, borders, glow, label, status-bar and pan styles), the meter
  (gradient or LED segments, colour stops from the loudest down), the clip colours
  and the animated effects it draws with their cost. The built-in themes are JSON
  files in `appearance/themes/`, embedded with `juce_add_binary_data` and read by
  `readTheme()`, which refuses missing, unknown or invalid values (all reported at
  once); colours are palette names, hex or `mix`/`alpha` formulas, so derived
  colours show where they come from. `ThemeLibrary::builtIn()` lists them in menu
  order; unknown ids fall back to Neon Grid.
- Contrast (Phase 5): `appearance::contrastProblems()` checks a theme against
  `colourPairs()` (every text/background and graphic/background combination the UIs
  draw: text 4.5:1, large text and graphics 3:1, WCAG 2 ratios), text on fills
  (`textRoleOn()` picks text or textOnAccent, whichever reads better), clip names and
  waveforms on every clip colour, the meter at every level, and status colours
  (record, mute, solo, clip, automation) at least 10 apart in CIELAB L*; the eight
  participant colours (Phase 9, `Theme::participants`, "participants" in the theme files,
  `participantColour()`) at least 3:1 on lanes, the piano roll's rows and the panels, a
  readable initial on each, and every two at least 30 apart (`colourDifference()`, CIE76
  Delta E). Decorative
  lines, translucent overlays and disabled text are exempt. A UI that draws a new
  combination adds it to `colourPairs()`; the tests run the check on every theme.
- Animation settings (Phase 5): `appearance::AnimationSettings` (level full /
  reduced / off, a switch per `AnimationEffect`, the level to go back to after
  "switch all off", following the system's reduce motion). An effect runs when the
  theme draws it, its switch is on and the effective level allows it: reduced drops
  moving backgrounds, glitch and panel transitions; a system asking to reduce motion
  caps full at reduced. `animationLoad()` adds up the running effects' costs (low 1,
  medium 2, high 3; rated low up to 4, medium up to 7). `AppearancePreferences` (theme
  id and animations) goes to the user settings as JSON; reading it never fails.
- Fonts (Phase 5): six OFL families as static TTF files in `appearance/fonts/`
  (two weights at most each), embedded with the themes; `appearance::bundledFonts()`
  lists them by family and style. `ui::desktop::ThemeFonts` loads them as JUCE
  typefaces once and gives the font for a theme's `FontSpec` (an unknown family falls
  back to the default sans-serif). The licences go into the app (`Licences/`) with
  `docs/THIRD_PARTY.md`, which lists every third-party component.
- Theming the desktop UI (Phase 5): `ThemedLookAndFeel` (a `LookAndFeel_V4`) draws
  JUCE's widgets from a theme: JUCE colour ids set from colour roles, fonts from font
  roles (a Label's `fontRole` property picks its role), shapes in the theme's corner
  style (`shapeOf()`), text on fills via `textColourOn()`. One subclass per built-in
  theme (`src/ThemeLookAndFeels.h`) adds what the data cannot say; `make()` picks it.
  Components ask `ThemedLookAndFeel::of(component)` for roles and never hold literal
  colours or fonts. `ThemeManager` (owned by `AppController`, created before the
  window and destroyed after it) owns the fonts and one look and feel per theme,
  sets the current one as JUCE's default (JUCE then restyles every window, dialog,
  menu and tooltip on screen), notifies its listeners and hands each preference
  change to the app, which keeps it in the user settings under "appearance".
- Themed components (Phase 5): components state what they are with
  `ThemedLookAndFeel::setFontRole()`, `setColourRole()` (a label's text, a toggle's
  fill when on: record, mute, solo, monitor, automation) and `setSurface()` (a
  display on an inset), and paint through `ThemedLookAndFeel::get(*this)`: lanes,
  grid, loop, playhead (`playheadReach()` is what a move repaints), clips
  (`clipStyle()` for the track's clip colour, its header strip and readable name),
  ruler, meters (gradient or LED segments from the theme's meter), track headers, the
  `Logo` and the `StatusBar` (recording state, warnings, rate and format; a shell
  prompt in Acid Terminal), which replaced the transport's status line. The mixer
  (`drawMixerStrip()`, effect and send slots), the effect editors (graph background,
  grid, labels, response curves with their fill, EQ band handles in series colours
  taken from the clip colours, the compressor's curve, level dot and gain reduction)
  and the automation lanes (shade over the clips, curve, dashed level, points,
  labels) draw the same way; `AutomationLanes::paintRow()` takes the look and feel of
  the lanes it paints on.
  Dialogs (export, audio settings, latency measurement, recovery, alerts) use the
  look and feel too; `ThemeManager` gives every open window the new background
  colour when the theme changes, since JUCE windows keep the one they opened with.
  File choosers, the macOS menu bar and the title bars stay native.
- Animation clock (Phase 5): `AnimationClock` (owned by `ThemeManager`) is the one
  timer behind every decorative animation, at 30 Hz. Animated components subscribe
  for the `AnimationEffect` they draw, say when they want frames, and repaint only
  what changes. It runs only while a subscriber of an active effect wants frames and
  the main window can be seen (`MainWindow` reports minimised, hidden and, on macOS,
  fully covered via `detail::WindowOcclusion`); otherwise no timer runs. The 60 Hz
  functional refresh in `MainComponent` (meter levels, playhead, status) is separate.
  `ThemeManager::isEffectActive()` combines the theme, the switches, the level and
  `SystemMotion` (macOS NSWorkspace, Windows SPI_GETCLIENTAREAANIMATION, GNOME's
  enable-animations via gsettings on a background thread), read at start and when
  the window becomes active. Platform code lives in `src/SystemQueries_apple.mm` and
  `src/SystemQueries.cpp`.
- Animations (Phase 5): components get frames through `AnimationLink` (an RAII
  subscription to the clock of their look and feel) and ask it whether the effect is
  active; each theme's look and feel draws the effect (`drawTimelineBackground()`,
  `drawPlayhead()` with a `PlayheadLook`, `drawLogo()` with the clock's time,
  `drawHazardBand()`, `drawRecordPulse()`, `drawMeterBar()` with a `MeterAnimation`).
  The logo is `BuildInfo::logoText` word by word (Phase 8): Neon Grid one line of tubes
  (first word in the accent, last in the second accent, those between smaller in the
  third), Acid Terminal every word but the last cut out of the accent block and the last
  after it, Synth Chrome stacked (the first word in chrome, the middle ones on the
  accent horizon line, the last spaced out to the same width in the second accent);
  `logoWidth()` sizes the transport's logo, and `MainWindow::minimumWidth` fits the
  transport bar with the widest (a UI test checks it in every theme). A view in no window
  (the UI tests') is told of a new theme by `MainComponent::themeChanged()`.
  `TrackLanes` paints its content (lanes, grid, loop, clips, automation) into an image
  of the visible area, redrawn only on `contentChanged()` (edits, view, selection,
  theme, size); frames put the image back and draw the background (under translucent
  lanes in Synth Chrome, over them in Neon Grid) and the playhead on it. Meters
  animate with the functional refresh, not the clock. Panel transitions: the mixer
  slides (`MainComponent::showMixer()`), and on a theme change a snapshot of the old
  look fades out (`ThemeCrossfade`, after `ThemeManager::Listener::
  themeAboutToChange()`); switching transitions off mid-way ends them at once.
- Theme and animation menus (Phase 5): View > Theme lists the library's themes as
  commands `MainComponent::firstTheme + index` (Cmd+1, Cmd+2, ...; ticked when in
  use) and Show Previews (`ThemePreviewsPanel`: a card per theme drawn with that
  theme's own look and feel, `ThemeManager::getLookAndFeelFor()`, with its fonts,
  shapes and meters; clicking one uses it). View > Animations opens `AnimationsPanel`
  (levels, a switch per effect with its cost and the theme's description, disabled
  when the level turns it off, the load, following the system), and All Animations
  Off (Shift+Cmd+A) toggles off and back. Panels are non-modal `PanelWindow`s that
  fade in with panel transitions. UI tests can write pictures of panels into the
  folder named by `DAW_UI_SNAPSHOTS`.
- Prerendered images (Phase 5): `PrerenderedImages` keeps images costly to paint
  (glows, background tiles) by key and size, painted once, least recently used
  dropped beyond 96; each look and feel has its own set, emptied when its theme
  leaves. Glows (`ThemedLookAndFeel::drawGlow()`, themes with `shape.glow` > 0) are
  painted this way.
- Desktop MIDI (Phase 6): MIDI tracks show "MIDI: All" (device and channel menu,
  `TrackInputControls`) instead of an audio input and no input meter; MIDI clips draw
  their notes in the clip colour, recordings as they come in (from the
  `RecordingController`'s live takes). A double-click on a MIDI clip opens it in the
  piano roll, on an empty part of a MIDI track makes a one-bar clip; Alt+drag copies
  clips, Cmd+D duplicates them (`ArrangeView::duplicateSelection()`), Alt+Cmd+T adds a
  MIDI track. The mixer's MIDI strips list the instrument first ("+ Instrument" when
  there is none; right-click to change, bypass or remove it). The colour roles
  `keyWhite`, `keyBlack` and `keyRow` are the piano roll's.
- Piano roll (Phase 6): `PianoRoll` is the lower panel in the mixer's place (E, or
  `MainComponent::editClip()`; X brings the mixer back): a toolbar (grid, quantise
  value, strength, ends, Quantise, Lanes), the keyboard (a click previews the key),
  the ruler, the notes and, under them, the velocity lane and the controller lanes.
  Its parts share a `PianoRoll::State` (session, clip, `PianoRollViewport`,
  selection, the length and velocity of the last note touched); every rule is the
  controller's (`NoteEditing.h`) and every edit one undo step through the session (a
  drag one gesture). A clip comes into view (its window and its keys) once the panel
  has its size. Controller lanes (`ControllerLane`) show the types the clip has events
  for and those chosen from the Lanes menu, as steps chased from the clip's start.
- Instrument editors (Phase 6): the effect editor window shows the synth (and any
  instrument without a view of its own) as a `SectionedEffectEditor` (a section per
  `ParameterInfo::group`, packed into three columns), the sampler as a `SamplerView`
  (the sample's waveform with its start and loop marked and its root key, Load...,
  Remove or a dropped file, then its controls) and the drum sampler as a
  `DrumPadsView` (sixteen pads, pad 1 at the bottom left, a click selects and plays
  one, a file dropped on a pad loads it, several fill the pads from there; the
  selected pad's controls and the kit's). Audio Settings lists the MIDI inputs (every
  one on until switched off). Cmd+I and drops import .mid files too; File > Export
  MIDI File... (Alt+Cmd+E) asks for type 1 or 0.
- Plugin windows (Phase 7): `EffectEditors` opens a `PluginEditorWindow` for an
  effect of type "plugin" (both derive from `EditorWindow`): a header (name and owner,
  format, maker, latency, CPU from `controller::PluginLoads`, a "Slow" warning, the
  NaN warning with Reactivate, Plugin Editor/Generic Editor, Bypass), then the plugin's
  own editor (`createEditorAndMakeActive()`, resizable if it is, the window following
  its size) or the `GenericEffectEditor` of its automatable parameters (values and
  texts from the plugin through `PluginHooks`), or a placeholder saying why there is no
  plugin (loading, missing, failed, kept back with "Load"). The window holds its plugin
  (`Session::sharePlugin()`) so the editor goes first; it floats over the app's windows
  and hides while another app is in front; it opens where that plugin's window was
  (`WindowPositions` by `PluginKey`, kept by the app in the user settings).
  `controller::PluginLoads` (fed four times a second by `MainComponent`) flags a plugin
  slow above half the block's duration on average or for 5 s after an overrun; the
  status bar names slow plugins; nothing is bypassed.
- Plugin browser and slots (Phase 7): `PluginBrowserPanel` (B, View > Plugin
  Browser) left of the tracks lists `controller::browserItems()` of the
  `PluginLibrary`'s catalogue (built-in ones too) with search, format, type and maker
  filters and favourites (the row's star; saved with the catalogue at the library's
  next update); rows drag out as `BrowserItem::dragDescription()` (`MainComponent` is
  the `DragAndDropContainer`) onto the arrange view's track area (a row: its track, or
  in the automation view a bus or the master; below the rows: a new track) or a mixer
  slot (`EffectSlots`, where dropped); a double-click goes to the track of the piano
  roll's clip or the first selected clip, else a new track; every drop goes through
  `controller::addFromBrowser()` and opens the editor. `EffectSlots` names plugins,
  draws placeholders (`SlotMark::absent`: "(loading)", "(missing)", "(failed)",
  "(off)", with "Load Plugin") and slow plugins (`SlotMark::slow`), and lists the
  catalogue's plugins by maker (and favourites) in "+ Effect" and the instrument menu.
  File > Open Without Plugins opens a project with its plugins off; after opening, an
  alert names plugins that are missing or failed (`Session::getUnavailablePlugins()`).
- Plugin Manager and the app (Phase 7): File > Plugin Manager... (`PluginManagerPanel`
  in a `PanelWindow`, refreshing itself four times a second): Scan for New Plugins,
  Rescan All, Cancel and the progress; pages Plugins (with why one is not hosted), Not
  Loaded (the blacklist, Retry) and Folders (defaults, then the user's own per format,
  a new one scanned at once; AU needs none). `AppController` owns the
  `PluginLibrary` (catalogue `Plugins.json` next to `DAW.settings`, the scanner next to
  the executable, `DAW_PLUGIN_SCANNER_NAME`), scans at launch, files the results each
  tick (`Session::pluginsChanged()` when the catalogue changed), loads plugins with
  JUCE's formats with editors, keeps the plugin windows' positions ("pluginWindows")
  and the last project ("lastProject") in the user settings, and owns a `CrashMarker`
  (`app/src/CrashMarker`): on a crash, signal handlers (JUCE's exception filter on
  Windows) write the `RunningPlugin` names into `CrashedPlugins.txt` with system calls
  only, then let the signal go on; the next start holds those plugins back
  (`Session::holdBackPlugins()`) and offers to open the last project.
- Co-op in the desktop UI (Phase 9): the app owns a `controller::CoopSession` (TLS links;
  updated before the session each tick; the copy saved when the app quits) and hands it
  to `MainComponent::setCoopSession()`; `AppServices::coopFolder` is where copies go
  (`Documents/MICINSTATION/Co-op`, or `Co-op` next to the settings with
  `--settings-dir=`), each in `controller::newCopyFolder()` named after the project. The
  Co-op menu: Host a Session..., Join a Session... (`CoopStartPanel`: the link and the
  name, both remembered in the settings; asks to save first, then waits for the server's
  answer, or says why it refused; Cancel stops trying), Session... (`CoopSessionPanel`: the
  state, the host's invite with Copy, New Code and Revoke and its time left, the
  participants with their chips (`drawParticipantChip()`), the host's Remove and Make
  Host, Play and Stop for Everyone, Follow, Leave and Close Session, both confirmed), Copy
  Invite Link, Play and Stop for Everyone, Follow the Shared Transport, Leave Session...,
  Close Session... (the host). The status bar shows "Co-op: 3 here" with a dot per
  participant connected (or connecting, reconnecting); the co-op notices and refused edits
  (`Session::takeEditProblem()`, unless a view took it) show as its warnings; the end of
  a session the copy did not leave is an alert. Invite links carry the project's name
  (`JoinLink::title`) for the joiner's folder.
- Co-op links and coming back (Phase 9): `micinstation://` links open the app (macOS
  `CFBundleURLTypes` in `Info.plist.in`, JUCE handing them to `anotherInstanceStarted()`;
  Windows the installer's `micinstation` URL protocol; Linux `x-scheme-handler/micinstation`
  in the desktop file, `Exec=MICINSTATION %u`, file:// URLs read as files):
  `AppController::openLink()` → `MainComponent::openCoopLink()` (Join or Host a Session
  with the link filled in). The app remembers the copy of the session it is in
  (`CoopPreferences::lastCopy`, kept while in one) and, started with nothing to open,
  goes back into it (`rejoinLastSession()`, `MainComponent::rejoinCoop()`); opening a
  project whose folder holds `.coop/session.json` does the same. A session that ended for
  good (removed, closed, left) deletes that file, so the copy opens as an ordinary project;
  a refusal for another version keeps it (`Client::canRejoinLater()`). The window title
  says "co-op" while in a session. Two copies of the app on one computer: start the second
  with `--settings-dir=<folder>` (settings, log and co-op copies of its own).
- Presence and locks in the desktop UI (Phase 9): views read the session through
  `controller::CoopSession` (`getOthers()`: each `CoopPeer` with its colour and
  `coop::Presence`; `findOtherHolder(scope)`; `describeFile()`: "Incoming",
  "Downloading 40 %"; `areFilesMoving()`; `getRevision()`), given to them by
  `MainComponent::setCoopSession()`. `TrackLanes` draws over its cached content, each in
  their colour, the others' selected clips, their playheads (dashed, while they play) and
  pointers with their initial; audio clips whose file is on its way are named so (the
  lanes redraw four times a second while files move). Track headers show who holds the
  track (a bar and their chip; the name's tooltip says so) and the chips of who looks at
  it; mixer strips their holder (a bar and a chip); effect and plugin editor windows say
  in their title who is editing their track. The piano roll draws the others with the
  same clip open: their selected notes and their pointer. Each tick `MainComponent` sends
  what this participant looks at (`ArrangeView::getPresence()`: the track pointed at or
  last clicked, the pointer, the selected clips; `PianoRoll::fillPresence()`: the clip,
  key and position, the selected notes); `CoopSession` adds the playhead and the client
  sends it only when it changes, at most 20 times a second.
- macOS asks the user before an app reads files in Documents, Desktop or Downloads;
  until they answer, file loads block in `open()`. Test from a session with audio
  copied outside those folders.

- Work kept safe (Phase 10), `controller/ProjectSafety`: `saveProject()` first copies
  what the file held into `Backups/<name> <date>.micin` next to it (the last 10; not for
  co-op copies, which save every 30 s). A backup opens as a new, unsaved project, its
  paths read from the project's folder. `ProjectRecovery` writes a recovery copy of the
  open project into the settings' `Recovery/` 60 s after unsaved changes appear (not while
  recording nor in co-op), with the plugins' states of that moment and without touching
  the project; it is removed as soon as nothing is unsaved and on a clean quit. Each run
  holds an inter-process lock on its copy: one nobody holds is offered at the next start
  (Recover / Delete / Not Now), and recovering opens it as unsaved changes to its file.

- Splitting and the clipboard (Phase 10): `Track::splitClip()` puts the rest just above
  the clip (a MIDI note crossing the cut ends there). `flattenClips()` joins pieces that
  meet and go on with the same audio into one segment, and `buildArrangement()` places
  pieces with the same file and origin (position - offset) from the same origin sample,
  so a split clip plays bit for bit as before. `Session::copyClips()` / `pasteClips()`
  keep an app clipboard (emptied with the project); notes use
  `controller::copiedNotes()` / `pastedNotes()`, kept by the piano roll. S splits at the
  playhead, Cmd+X/C/V.

- Clip gain and fades (Phase 10, format version 7, network protocol 2): an audio clip has
  a gain (linear, 0 to +24 dB) and a fade in and out in ticks, linear, written only when
  not neutral. `ClipSegment` carries them with the clip's own edges (a covered clip's
  segment may start mid-fade); the 5 ms edge fade is left out where the clip's own fade
  starts, and a neutral clip is mixed sample for sample as before. A split gives each half
  the fade of its own end.

- Fades and gain in the timeline (Phase 10): `TrackLanes` draws a selected audio clip's
  fade handles at its top corners and its gain tag (dB) at the bottom left, both dragged
  (one gesture each, a double-click on the tag is 0 dB); the waveform is scaled by both.

- Crossfades (Phase 10): a clip's own fade over another clip of its track is a crossfade,
  an exception to "the clip on top hides what it covers": `flattenClips()` makes it
  constant power (sine) and puts what lies below it, fading the other way (cosine), in
  `ArrangementTrack::underneath`, which the mixer adds to the segments and the streaming
  plan covers. A neutral clip still hides what it covers. `Session::crossfadeClips()`
  (Alt+Cmd+F) sets the fades of clips that overlap in part.

- FLAC and MP3 (Phase 10, `engine/io/AudioFormats`): clips stream WAV, AIFF and FLAC,
  all exact in length and seeking; samples also load MP3 whole. An imported MP3 is
  converted (`convertToWav()`, 32-bit float at its rate, its length counted frame by frame
  (`countMp3Samples()`, since JUCE only guesses it without a VBR header), on the message thread) into the
  project's `Audio/` folder, or one's own folder in co-op, so a project never saved is
  saved first (`Session::needsProjectFolder()`). The encoder's leading silence stays.

- FLAC and stems (Phase 10): an export is WAV or FLAC (16 or 24 bits). Stems are a file
  per heard track and per fed bus in a new "<name> stems" folder, without the master's
  effects (its fader stays), all as long as the mix with its tail
  (`BounceSettings::silentAfter`): a track stem has no sends, a bus stem only the tracks
  sending to it, with `ArrangementTrack::toMix` off. Each render starts effects and
  plugins afresh (`EffectInstance::restart()`).

- MP3 export (Phase 10): the `lame` program next to the app (`cmake/Lame.cmake`: LAME 4.1
  from its sources, our `config.h`; LGPL, never linked) encodes a temporary float WAV
  (`engine/io/Mp3Encoder`), at a constant 128 to 320 kbit/s, 44.1 or 48 kHz. Its licence
  ships in `Licences/LAME/`, its source archive with every release; without the program
  the choice is greyed out.

- Sample library (Phase 11): `controller::SampleLibrary` lists the audio files of the
  folders the user chose on worker threads (macOS may hold a read until the user answers)
  and searches them; folders and favourites are its JSON, kept by the app.
- Audition (Phase 11): `engine::Audition` plays one sound, whole in memory at the device
  rate, over the output after the master and its meter, also while stopped; a new one or a
  stop fades over 5 ms; clips come back to the message thread to be freed. Never while
  recording or measuring latency, never in exports.

- Presets (Phase 11): `model::EffectSettings` and `toPresetJson()` / `readPreset()`
  (`.micpreset`, `currentPresetVersion`, an effect written exactly as projects write it,
  so a change to that is a change to presets too). `controller::savePreset()` keeps them
  in `<settings>/Presets/<type or format-id>/` with their sample files copied beside them
  (a kit is a drum sampler preset). `Session::applyPreset()` changes the effect in place
  (its automation stays) in one undo step: everything the effect has is set, and for a
  plugin its state is kept first, then set undoably (the listener hands it over).

- Factory presets (Phase 11): `tools/make_factory_content.py` synthesises a drum kit and
  writes it with a few synth presets into `controller/factory/` (embedded);
  `controller::installFactoryPresets()` writes them into the user's presets folder once per
  version of the content (bump its marker when they change).

- Browser pages (Phase 11): the panel left of the tracks (B) has Plugins
  (`PluginBrowserPanel`), Samples (`SampleBrowserPanel`: the library, preview on a click,
  `Session::audition()`) and Presets (`PresetBrowserPanel`). Drags are described
  "sample:<path>" (the arrange view hands them to the lanes' file drop; the sampler and the
  drum pads take them too) and "preset:<path>" (`controller::draggedItemFor()`, then
  `addFromBrowser()`: an instrument preset on a track already playing that instrument loads
  in place). Effect and plugin editors have a Presets button (`PresetButton`).

- Takes (Phase 12): with Loop on and punch off a recording goes round the loop
  (`RecordingSetup::loopStart/End`, `Transport::setRecordingLoop()`, frozen at the start),
  captured as one run, so the outcome's positions count on past the loop.
  `controller::layoutTakes()` makes it one clip a pass long whose `model::ClipTakes` are
  offsets into it (clip properties "takes" and "take"; audio and MIDI alike);
  `Clip::selectTake()` / `Session::setClipTake()` move the offset between them, keeping
  trims and splits. The recovery journal keeps the pass length. The lanes draw only the
  pass in progress and tag a clip "2/4" (a menu; T and Shift+T); the piano roll's "select
  all" and "quantise everything" keep to the notes of the take that plays.

- Writing automation (Phase 14): `Session::setAutomationWrite()` (off / touch / latch,
  app-wide, not saved). While playing, a setter for a volume, pan, send level or effect
  parameter goes to a pass instead of the model (plugin editor gestures too); the held
  target's curve is left out of the arrangement (`buildArrangement()`'s value override),
  so the hand is heard. `writtenPass()` (`AutomationEditing`) puts the pass's samples,
  thinned to 0.5 % of the range, over the covered stretch of the lane only. Touch ends on
  release (without a drag, 0.5 s of song after the last move), latch at the stop; a loop
  wrap or seek ends and restarts it; each pass is one undo step and switches the owner to
  Read. Views enable a control with `canMoveControl()`. In co-op the lock is asked at the
  start and at the write.
- MIDI controllers (Phase 14): `AudioDeviceHost` queues every controller message for the
  message thread (`takeControlChange()`); assigned ones (`setAssignedControllers()`, atomic
  bits) do not reach the engine. `controller::MidiControl` keeps the assignments (CC and
  channel to a `MidiTarget` naming no project object: transport, master volume, volume and
  pan of the track at a position, a parameter of an effect or plugin kind, the one whose
  editor was used last), learns them (move a control on screen or choose a transport
  action, then the knob), applies pickup and makes moves less than 0.5 s apart one undo
  step (`Session::setControl()`). `MidiAssignmentsPanel` (Transport > MIDI Assignments)
  edits them; they are JSON in the user settings ("midiAssignments").

- Time stretching (Phase 15, format version 10, network protocol 5): an audio clip has a
  stretch (timeline time over file time, 0.5 to 2, written only when not 1); its offset,
  length, fades and takes are timeline time in the stretched audio. `engine::io::
  stretchFile()` (Signalsmith Stretch, offline, seeded, exact length) makes a 32-bit float
  copy of the whole file, which `controller::StretchCache` renders on a worker thread into
  `<settings>/Stretched` (named by path, size, date and stretch; unused 30 days: deleted).
  The clip then plays that file like any other (`Session::getPlayedFile()`, a
  `ClipFileLookup` in `buildArrangement()`), so nothing in the audio callback stretches;
  until it is there the clip is silent. Exports render what is missing first. The cache is
  never part of a project nor sent in co-op. `Session::setClipStretch()` scales offset,
  length, fades and takes in one undo step; `fitToTempo()` (`ClipEditing`) takes the file
  as 1 to 64 bars. In the timeline, Alt+drag on the end stretches (applied on release) and
  the clip's menu has Fit to Tempo and Original Speed.

## Project file format rules

- Any change to what is written to disk bumps `model::currentFormatVersion`
  (`model/include/daw/model/FormatVersion.h`) and appends a migration to the chain
  in `model/src/ProjectFile.cpp` that upgrades the previous version's JSON.
- Update the golden test ("The file format is exactly the documented JSON") in the
  same commit, and add a test that loads a file of the previous version.
- Never reuse or rename a JSON field without a migration; unknown fields are ignored
  on load, files from newer versions are refused with a message.

## Audio thread rules (non-negotiable)

Inside the audio callback and everything it calls (`Engine::process` and below):

- no memory allocation or deallocation: no `new`/`delete`, no growing containers,
  no building `juce::String`s, no capturing `std::function`s;
- no locks or mutexes, no waiting on other threads;
- no file or network I/O;
- no logging (`DBG` included);
- no blocking calls or system calls that may block.

UI ↔ engine communication goes only through lock-free queues (single producer,
single consumer) or atomics. Memory the audio thread stops using is sent back on a
queue and freed on another thread. Mark audio-thread functions `noexcept` and say
"Audio thread" in their doc comment.

- Queues: `daw::engine::rt::SpscQueue<T, Capacity>` (fixed capacity, no allocation).
- Every test that exercises audio-thread code runs it through
  `daw::test::heapOperationsDuring(...)` (`tests/support/RealtimeCheck.h`) and
  requires 0. It counts operator new/delete everywhere; in the `linux-rtsan` CI job
  RealtimeSanitizer also aborts on malloc, locks, blocking system calls and I/O.
  Keep Catch2 assertions outside the checked lambda (Catch2 allocates).
- Test plugins (Phase 7, `tests/plugins/`): gain, latency (777 samples), synth (its
  output shows the notes it holds, like `TestInstrument`), NaN, sidechain (VST3 only:
  adds half its key), and two faulty ones
  that crash or hang when loaded, all doing what `core/TestPluginCore.h` says. They
  are written against the formats' SDKs, not JUCE (MIDI 1.0 velocities, so 7-bit
  values reach every format exactly): VST3 on every platform
  (`pluginterfaces/` only, built into `<build>/test-plugins/VST3/`, the faulty ones
  into `Faulty/VST3/`, which only the out-of-process scanner may load), AU v2 on
  macOS (Apple's Audio Unit SDK, linked into the tests and registered for the test
  process only by `registerTestAudioUnits()`; nothing is installed) and LV2 where
  LV2 is hosted (`DAW_HOST_LV2`: on on Linux; switch it on elsewhere to test the LV2
  paths). `tests/support/TestPlugins.h` finds and loads them.
- `daw::test::SimulatedDevice` (`tests/support/SimulatedDevice.h`) plays the sound
  card: it drives `AudioDeviceHost`'s callback with known input, variable block
  sizes, switched-off channels, a loopback cable with a known latency and a stream
  counter that can start near 2^32.

## Verification

- Nobody can listen from the development environment: verify DSP with numeric
  tests (exact sample counts, bit-exact output, measured levels and frequencies
  with explicit tolerances).
- When a human listening test is really needed, write down exactly what to try and
  what should be heard.
- Zero warnings on all three platforms: project targets use `cmake/Warnings.cmake`
  (`-Werror` / `/WX`). JUCE and Catch2 headers are system headers and don't count.

## Conventions

- Types `PascalCase`; functions, variables and constants `camelCase`; macros
  `DAW_UPPER_CASE`.
- One main class per file, named after it. `#pragma once` in headers.
- Include order: own header, project headers, JUCE/Catch2, standard library.
- Formatting follows `.clang-format` (Allman braces, 4 spaces, 100 columns).
- No `using namespace` in headers. Use `[[nodiscard]]`, `const` and `noexcept`
  where they carry meaning.
- Code, comments, commit messages and UI text in English.
- Test case names in plain ASCII: CTest passes each name on the command line, and on
  Windows other characters arrive mangled, so the test is not found and fails.
- Commits are authored as `tavanzz` with the GitHub noreply address
  (`94704314+tavanzz@users.noreply.github.com`, set in the repository's git config):
  the repository is public, so no personal email in new commits.
- Closing a phase: the pull request goes into `main` as a true merge commit (never a
  squash), with `gh pr merge <N> --merge --author-email
  94704314+tavanzz@users.noreply.github.com` (otherwise GitHub authors it with the
  account's email), then an annotated tag `vX.Y.0` on that merge commit.
- Comments explain why, not what.
- Desktop UI components hold no literal colours or fonts (`juce::Colour(...)`,
  `Colours::...`, `FontOptions`, `juce::Font(...)`): they use theme roles through
  `ThemedLookAndFeel`. Checked by `architecture.ui_literals`
  (`cmake/CheckUiLiterals.cmake`); only the look and feel files are exempt.
- Message boxes go through `showAlert()` (`Alerts.h`), JUCE's alert window in the
  theme, never `NativeMessageBox`; it reports button indices as `NativeMessageBox`
  does.

## Commands

```bash
cmake --preset debug            # configure; downloads JUCE and Catch2 the first time
cmake --build --preset debug    # build the app and the tests
ctest --preset debug            # run all tests
```

- Release build: same commands with the `release` preset.
- macOS universal binary (arm64 + x86_64): preset `macos-universal` (Release). Run the
  Intel slice of the tests with `arch -x86_64 build/macos-universal/tests/daw_tests`.
- LV2 hosting off Linux, to test its code paths: configure with `-DDAW_HOST_LV2=ON`
  (e.g. `cmake --preset debug -B build/lv2-check -DDAW_HOST_LV2=ON`).
- RealtimeSanitizer build (Linux, Clang 20+ only; Apple Clang lacks it): preset
  `linux-rtsan`, run in CI. Pass `-DCMAKE_CXX_COMPILER=clang++-NN` for a versioned Clang.
- Run the app: `open build/debug/app/daw_app_artefacts/Debug/DAW.app`
- Run some tests only: `build/debug/tests/daw_tests "[engine]"`
- UI tests (themes, windows; JUCE's GUI running): `build/debug/tests/daw_ui_tests`. On
  Linux without a display, run them (or `ctest`) under `xvfb-run -a`. With
  `DAW_UI_SNAPSHOTS=<folder>` they also write pictures of the panels, the window (with
  and without automation), the effect editors and the export dialog in every theme.
  They play a full project twice, once with the window switching themes and animation
  levels between audio blocks, and require the same audio bit for bit, the same
  project JSON, revision, undo state and export.
- Build directories live in `build/<preset>/`; downloaded archives in `.cache/deps/`.
- Listening tests: `docs/LISTENING_TESTS.md`; reference files, the Phase 2 demo
  project, the Phase 3 recording project, the Phase 4 effects and delay
  compensation projects, the Phase 6 instruments project, MIDI files and samples and
  the Phase 7 plugins project (two plugins installed nowhere) from
  `python3 tools/make_listening_test_files.py` (into
  `build/listening-tests/`; add `--long` for the hour-long streaming file).
- Benchmarks (Release only, not in CTest): `build/release/tests/daw_bench` (mixing),
  `build/release/tests/daw_stream_bench` (streaming and recording),
  `build/release/tests/daw_fx_bench` (effects), `build/release/tests/daw_instrument_bench`
  (instruments: cost per voice, voices per budget), `build/release/tests/daw_plugin_bench`
  (what hosting a plugin costs per block), `build/release/tests/daw_coop_bench` (a co-op
  session's bandwidth, delay and CPU on the simulated network) and the interface's cost per theme and
  animation level, `"build/release/tests/daw_ui_bench_artefacts/Release/DAW UI
  Bench.app/Contents/MacOS/DAW UI Bench"` (opens a window, always on top, for about
  four minutes); results in `docs/PERFORMANCE.md`.
- Packaging locally (no account needed): `cmake --preset macos-universal`, build, then
  `packaging/macos/sign.sh <DAW.app> -`, `make-dmg.sh`, `verify.sh <dmg> unsigned` and
  `python3 packaging/release_checks.py smoke|update ...` (`docs/RELEASING.md`). Release
  checks of the app: `DAW --settings-dir=<folder> --smoke-test=new|scan|<project>
  --smoke-result=<json>`; `DAW --version`. Release notes: `python3 tools/release_notes.py
  <tag>`.
- The co-op server alone: `cmake -S . -B build/server-only -G Ninja -DCMAKE_BUILD_TYPE=Release
  -DDAW_SERVER_ONLY=ON`, then `cmake --build build/server-only --target daw_server_program`;
  `build/debug/server/micinstation-server --data <folder> --public 127.0.0.1:7443` locally
  (`docs/SERVER.md`); the image: `docker build -f server/Dockerfile .`.
- Screenshots for checking the UI from a session: capture only the app's window
  (`screencapture -l <window number>`), never the whole screen. The app's
  `--show=previews,animations,mixer,editors,browser,plugins` option opens the theme
  previews, the animation settings, the mixer, the first track's effect editors, the
  plugin browser and the Plugin Manager, so they can be
  captured without clicking. The theme and the animations come from the user settings ("appearance" in
  `DAW.settings`, JSON): back the file up before changing them for screenshots and
  put it back afterwards.

## CI

Releases are made by `.github/workflows/release.yml` from tags (Architecture, Release
workflow; `docs/RELEASING.md`), apart from the CI below.

GitHub Actions (`.github/workflows/ci.yml`) runs on every pull request and on every
push to `main`: configure, build and test with the `debug` preset on Linux (GCC),
macOS (Apple Clang) and Windows (MSVC), plus the `release` preset on Linux, where
optimiser-only warnings show up, and the `linux-rtsan` preset with Clang 22 from
apt.llvm.org. The `server-image` job builds the co-op server's Docker image, starts it and
probes it over TLS with the host link it made.

- Third-party actions are pinned by commit SHA, with the version in a comment.
- The repository is public (since Phase 2), so standard runners cost nothing; still
  push finished steps, not every edit, to keep runs readable. A newer push to the
  same branch cancels the run in progress.
- Linux packages needed by JUCE are listed in the workflow and in the README; keep
  the two lists in sync. On Linux the tests run under `xvfb-run` (the UI tests need a
  display); with no window manager there, the UI tests first create the X11 atoms
  JUCE only looks up (`tests/support/WindowManagerAtoms.h`).
- When fixing a red CI job: at most 3 attempts on the same job. If it is still red
  after the third, stop pushing and explain the problem (what fails, suspected
  cause, what was tried) instead of trying again.

## Workflow

- Small steps, one commit per working step: it builds, all tests pass, zero warnings.
- Phase work happens on a branch (`phase-N`) with a draft pull request into `main`;
  CI must be green on Windows, macOS and Linux.
- Updating JUCE (or any dependency with a patch in `cmake/patches/`): go through
  `cmake/patches/README.md` in the same commit. Delete a patch the new version makes
  useless; otherwise make it again if it no longer applies (the configure says so), and
  check again what it is for (the JUCE patch: no microphone request at launch).
- Don't implement later phases (comping between takes, nested groups, CLAP, plugin sandboxing,
  MPE, MIDI clock, mobile, editing one track together in co-op,
  playing live together) beyond keeping the architecture ready for them.

## Status

Phase 1 (done, released as v0.1.0): a desktop app that picks the audio output device, loads a WAV
or AIFF file, plays it with play/stop/pause/loop, shows the waveform with a playhead
and a level meter. Plus unit tests and CI on Windows, macOS and Linux.

- [x] 0. Skeleton: CMake, presets, dependencies, empty modules, architecture tests
- [x] 1. CI on GitHub Actions (Windows, macOS, Linux)
- [x] 2. Real-time primitives: lock-free queue, allocation guard for tests
- [x] 3. WAV/AIFF loading and sample-rate conversion
- [x] 4. Transport: play, pause, stop, loop, seek, de-click fades
- [x] 5. Level meter and waveform peaks
- [x] 6. Project model and versioned project files
- [x] 7. Desktop UI and audio device output
- [x] Listening tests (`docs/LISTENING_TESTS.md`): all 14 passed on macOS, 2026-10-30

Phase 2 (done, released as v0.2.0): multitrack and mixer. Several audio tracks
with clips on a timeline (add, move, trim start/end, delete; one load per file), a
ruler in time and bars (fixed tempo and metre per project), grid with snap, zoom and
scroll, playhead, loop region; a mixer with volume, pan, mute, solo and meters per
track plus a master bus; WAV export (bounce) through the same code as real-time
playback; undo/redo for every project change; project format version 2 with a
migration from version 1. Out of scope: recording, MIDI, effects, plugins,
automation, mobile UI.

- [x] 0. Plan (this list) and draft pull request
- [x] 1. Timeline time in the model: ticks, tempo and metre, conversions, grid, snap
- [x] 2. Multitrack model: track mixer settings, clip position/offset/length, ids,
      undoable editing operations
- [x] 3. Project format version 2 and the migration from version 1
- [x] 4. Audio sources: `AudioSource` interface, `SourcePool` loading each file once
- [x] 5. Mix renderer: immutable `Arrangement` snapshot, sample-exact clips,
      volume/pan/mute/solo with smoothing, track and master meters
- [x] 6. Engine on the timeline: atomic snapshot exchange, crossfade on structural
      changes, transport over the timeline with a loop region
- [x] 7. Offline bounce to WAV (16/24-bit, 32-bit float; sample rate; dither)
- [x] 8. `controller` module: session, snapshot building, timeline viewport and ruler,
      clip drags with snap
- [x] 9. Benchmark: tracks per audio callback budget (Release)
- [x] 10. Desktop UI: timeline, track headers, clip editing, zoom/scroll, loop, snap
- [x] 11. Desktop UI: mixer, export dialog, undo/redo, new project, unsaved changes
- [x] 12. Listening-test files and `docs/LISTENING_TESTS.md` for Phase 2
- [x] Listening tests (`docs/LISTENING_TESTS.md`): all 31 passed on macOS, 2026-10-30

Phase 2 decisions (agreed before starting):

- Overlapping clips on a track: the topmost (most recently added or moved) covers
  the ones below without cutting them; moving it away reveals them again.
- Pan law: constant power (sin/cos), compensated so the centre is 0 dB on both
  channels; hard left = +3 dB left, silence right. A neutral track plays exactly
  like Phase 1.
- Changing the tempo keeps clips at their time position; only the grid moves.
- Stop returns to where playback started; Stop while stopped goes to 0. Without
  loop, playback stops at the end of the last clip and returns to where it started.
- Clip edges: a 5 ms fade only on cut edges (trimmed, or covered by another clip);
  an untrimmed file plays exactly as it is.
- Undo covers clips, tracks, mixer, tempo/metre and the loop region; loop on/off,
  snap, grid, zoom and the playhead are not undoable (snap and grid are still
  saved in the project).
- Export: 44.1/48/88.2/96 kHz (device rate preselected); 16/24-bit integer or 32-bit
  float (24 preselected); TPDF dither at 16 bit only; range = whole project or the
  loop region. The export starts at full level on its first sample (no transport
  fade-in); apart from that fade it equals real-time playback sample for sample.
- Shortcuts: Cmd+O open project, Cmd+I import audio, Cmd+N new project, Cmd+T new
  track, X mixer, N snap, Cmd while dragging bypasses snap, Backspace or Delete
  deletes the selected clips. Several dropped files: one new track each, all at the
  same position.

Phase 3 (done, released as v0.3.0): audio recording. Input device and channels;
each track records mono or stereo from chosen inputs; arming and recording on several
tracks at once; input monitoring per track (off / auto / on) and input meters;
latency compensation (driver-reported plus a manual offset, and a loopback
measurement tool) so recordings line up to the sample with what was heard; metronome
and count-in; punch in/out on the loop region; every recording becomes clips in one
undo step, files in the project's `Audio/` folder with relative paths; recordings
can be discarded; recovery of interrupted recordings after a crash; disk-space
checks; macOS microphone permission (ready for iOS); playback and recording stream
from disk. Out of scope: multiple takes and comping, MIDI, effects, plugins,
automation, mobile UI.

- [x] 0. Plan (this list) and draft pull request
- [x] 1. Audio input in the engine: input channels from the device, channel mapping,
      input meters; simulated device for tests
- [x] 2. Project format version 3: track input, monitoring and arm; metronome,
      count-in, punch and recording format; migration from version 2
- [x] 3. Input monitoring: per-track input/timeline switch with ramps, off/auto/on,
      transport fade on the timeline part only, mixer running while stopped
- [x] 4. Metronome and count-in, sample-exact on the tempo map's beats
- [x] 5. Recording pipeline: lock-free audio FIFO, WAV writer thread, overrun and
      disk-space reporting
- [x] 6. `Recorder` in the engine: latency-compensated capture, several tracks,
      punch in/out
- [x] 7. Recording in the controller: files, clips in one undo step, discard,
      errors, disk-space checks
- [x] 8. Crash recovery: recording journal, WAV repair, recovery on open
- [x] 9. Latency measurement with a loopback cable
- [x] 10. Disk streaming in the engine: block cache, read-ahead thread, sample-rate
      conversion while streaming, dropout reporting
- [x] 11. Streaming everywhere: source pool, transport waiting for data, export
- [x] 12. Microphone permission and app wiring (input device, latency offset)
- [x] 13. Desktop UI: arm, monitoring, inputs, input meters, record/metronome/
      count-in/punch controls, live recording clips
- [x] 14. Desktop UI: audio and recording settings, latency measurement, recovery,
      warnings
- [x] 15. Benchmark: tracks streamed and recorded at once (Release)
- [x] 16. Listening tests and files for Phase 3 (`docs/LISTENING_TESTS.md`)
- [x] Listening tests (`docs/LISTENING_TESTS.md`): all 18 passed on macOS, 2026-11-03

Phase 3 decisions (agreed before starting):

- Monitoring: a track plays either its timeline or its input, never both; the switch
  is a 5 ms ramp, and the input goes through the track's volume, pan, mute, solo and
  meter. Auto: the input is heard while the track is armed and the transport is
  stopped, during the count-in, and while recording inside the recorded range (with
  punch: between punch in and punch out only); otherwise the timeline. On: always the
  input. Off: never.
- New tracks take input 1 (mono). Stereo inputs are channel pairs 1+2, 3+4, ...
- Recording in a project that was never saved first asks to save it.
- Recording is linear (Phase 12 changes this with Loop on: see takes): loop playback is
  suspended while recording, seeks are ignored,
  the end of the project does not stop the transport.
- Punch: when on, the loop region is the recorded range. The file keeps everything
  captured (count-in, pre-roll and post-roll) as handles; the clip is trimmed to the
  punch range, so its edges get the usual 5 ms fades.
- If the disk cannot keep up (FIFO overrun), recording stops; the audio up to the
  overrun is kept and an error says where it happened. Disk space: at least 1 minute
  of recording time to start, a warning below 10 minutes, a clean stop at 10 seconds.
- Files: `Audio/<track name> <n>.wav` next to the project, never overwritten; WAV at
  the device rate, 24-bit by default (16-bit and 32-bit float available). Save As to
  another folder copies the project's recordings into the new `Audio/` folder.
- Undo removes recorded clips and keeps their files (redo needs them). Discarding a
  recording in progress (Cmd+., after the confirmation "Discard the recording and
  delete its files?") deletes its files and adds no clip. Escape never discards a
  recording; at most it closes dialogs.
- Arm state is saved in the project and is not undoable (like loop on/off); track
  input and monitoring mode are undoable.
- Metronome: when on, it clicks during playback and recording, after the master
  fader, never in exports or on the master meter. Count-in: 1 bar (or 2) of clicks
  only before recording starts, the timeline silent.
- Latency offset: user settings, per input/output device pair and sample rate.
- Microphone permission is asked for the first time an input is needed (arming,
  monitoring, the input settings, a project with armed tracks), not at launch.
- Disk streaming: a fixed 512 MB block cache.
- Shortcuts: R record, K metronome, Shift+K count-in, P punch, Cmd+. discard the
  recording in progress (with confirmation).
- The one-hour recording test records 48 kHz mono 24-bit to disk and reads it back
  (8 kHz if it takes more than about a minute in the Debug jobs).

Phase 4 (done, released as v0.4.0): effects and automation. An insert chain
per track, per bus and on the master (add, remove, reorder, bypass, also while
playing, without clicks); aux buses fed by pre- or post-fader sends; built-in
parametric EQ (with high- and low-pass), compressor, limiter, tempo-synced delay and
reverb; plugin delay compensation keeping tracks, buses and sends aligned to the
sample; automation lanes for volume, pan, sends and every effect parameter (points
edited with the mouse, linear and curved segments, read/off); generic effect editors
plus dedicated EQ and compressor views; project format version 4 with a migration
from version 3. Out of scope: external plugins, sidechain, presets, MIDI, takes and
comping, mobile UI, writing automation live (touch/latch).

- [x] 0. Plan (this list) and draft pull request
- [x] 1. Effect interface (`fx::Effect`) and the host's slot: parameters, ramps,
      dry/wet fades, latency, NaN/Inf guard, denormals; test effects
- [x] 2. Insert chains in the mixer and the engine: persistent instances across
      snapshots, per-track clip crossfade, tails after stop; bit-identical to Phase 3
      with empty or bypassed chains
- [x] 3. Aux buses and pre/post-fader sends, mute and solo rules
- [x] 4. Plugin delay compensation: latencies, compensation delays, the heard
      position (playhead, metronome, count-in, recording), latency changes, export
- [x] 5. Automation in the engine: curves, per-sample values at the audio's position,
      volume, pan, sends and effect parameters
- [x] 6. Equaliser: SVF bands, Butterworth high/low-pass, response function
- [x] 7. Compressor and limiter, gain-reduction meters
- [x] 8. Delay: tempo sync, ping-pong, filtered feedback
- [x] 9. Reverb: feedback delay network with an exact decay time
- [x] 10. Project format version 4: effects, buses, sends, automation; migration from
      version 3
- [x] 11. Controller: chains, buses and sends in the session, effect instances,
      arrangement building with latencies, NaN reports
- [x] 12. Controller: automation editing and undo, values for the UI, export with tail
- [x] 13. Benchmark: cost of each effect, tracks with a typical chain per budget
- [x] 14. Desktop UI: inserts, sends, bus strips and master inserts in the mixer
- [x] 15. Desktop UI: generic effect editor, EQ curve, compressor view
- [x] 16. Desktop UI: automation lanes
- [x] 17. Listening tests and files for Phase 4 (`docs/LISTENING_TESTS.md`)
- [x] Listening tests (`docs/LISTENING_TESTS.md`): all 19 passed on macOS, 2026-11-03

Phase 4 decisions (agreed before starting):

- Effect interface: parameters with stable string ids, ranges, scales and
  normalised 0..1 mapping; the host owns the values and hands every block a constant
  or a per-sample value per parameter (ramps and automation already applied), so
  automation is sample-exact and block-size independent; `prepare()` on the message
  thread, `process()` and `reset()` noexcept on the audio thread; latency and tail
  length; opaque extra state for future plugins.
- Inserts are pre-fader on tracks and buses, post-fader on the master (a limiter
  there holds its ceiling in exports too). Buses go to the master only: no sends
  from buses, no bus to bus. A bus has inserts, volume, pan, mute and a meter, no
  solo. (Phase 13 adds group buses, with solo and tracks routed into them.)
- Post-fader sends tap after volume and pan, pre-fader sends after the inserts. A
  track that is not heard (mute, or another track soloed) sends nothing; solo never
  mutes a bus. A new send is post-fader at 0 dB (-inf to +6 dB); one send per bus
  per track.
- Chain changes: adding, removing or bypassing fades the effect's dry/wet over
  10 ms; moving an effect fades it out at its old place while a new instance with
  the same parameters fades in at the new one. A bypassed effect is not processed,
  starts from a clean state when re-enabled and keeps its latency.
- Parameter changes ramp over 20 ms in the normalised domain (in the host); choice
  parameters (filter type, slope, sync) switch with an internal 10 ms crossfade.
- A change of the total latency while audio runs: 5 ms fade-out, silence while the
  new latency fills, 5 ms fade-in. While recording such edits are refused.
- Delay compensation delays the faster paths; monitored inputs go through the
  track's chain and get the compensated latency too (no low-latency mode).
- Automation mode per track, bus and master: read or off (not undoable; points
  are). Targets: volume, pan, send levels, every automatable effect parameter, bus
  volume and pan, master volume; not mute or bypass. Segments linear or curved
  (tension -1 to 1, Alt+drag); points snap to the grid (Cmd bypasses); values stored
  normalised (volume with the fader law). In read, automated controls follow the
  curve and cannot be dragged. Lane visibility is view state (not saved). Shortcuts:
  A automation lanes, Shift+Cmd+T new bus.
- EQ: 8 bands (high-pass, low shelf, 4 bells, high shelf, low-pass); Butterworth
  high/low-pass 6 to 48 dB/oct; gains +-24 dB, Q 0.1 to 18; trapezoidal SVF filters;
  no analyser.
- Compressor: feed-forward, peak detector in dB, linked channels, no latency;
  threshold -60 to 0 dB, ratio 1:1 to 20:1, knee 0 to 24 dB, attack 0.1 to 100 ms,
  release 10 to 2000 ms, makeup 0 to 24 dB, mix; attack and release are time
  constants (63 %).
- Limiter: sample peak (true peak later), fixed 1.5 ms lookahead (its latency),
  ceiling -24 to 0 dB (-0.3 by default), gain 0 to 24 dB, release 1 to 1000 ms.
- Delay: up to 4 s, feedback 0 to 95 %, sync 1/64 to 1/1 with dotted and triplets,
  stereo or ping-pong, low/high cut in the feedback; time changes crossfade between
  two taps over 50 ms (no tape pitch effect).
- Reverb: 16-line feedback delay network with light modulation; pre-delay 0 to
  250 ms, decay (RT60) 0.2 to 20 s, size, damping, low/high cut, width, mix.
- Delay and reverb start at 100 % wet on a bus, 25 % on a track or the master.
- An effect that outputs NaN or infinity is reset and silenced (not passed dry,
  which could be much louder), and reported; it stays silent until re-enabled.
- Denormals: flush-to-zero on the audio and export threads (the same mode, so
  exports still equal playback); effects skip work when input and state are exactly
  zero.
- Tails ring on after stop and pause. Export option "Include tail" (on): after the
  end, without clips, until the mix stays below -96 dBFS for 1 s, at most 30 s.
- One editor window per effect; delay, reverb and limiter use the generic editor.
- Effects are saved as type, bypass and parameters by id in real units (Hz, dB,
  ms), plus optional opaque data for future plugins. A device sample-rate change
  recreates the effects.

Phase 5 (done, released as v0.5.0): themes and animations. Three cyberpunk
themes (Neon Grid, Acid Terminal, Synth Chrome) applied to the whole interface:
transport, tracks, timeline, clips, ruler, mixer, meters, automation lanes, effect
editors (EQ curve and compressor gain reduction included), dialogs, menus and
alerts; switched live, without a restart; the choice is a user setting, not part of
the project (default Neon Grid). Animations at three levels (Full / Reduced / Off)
with a switch per effect, following the system's "reduce motion" setting. Theme
values live in a GUI-free data module the mobile UI can reuse; one LookAndFeel per
theme in `ui/desktop`; bundled OFL fonts; one shared animation timer; UI frame time
measured in Release. The project format does not change. Out of scope: a custom
theme editor, a light theme, interface scaling, the mobile UI, MIDI.

Steps 7 and later restyle the Phase 4 components (inserts, effect editors,
automation lanes), so they started once Phase 4 was in `main` (v0.4.0) and merged
into `phase-5`.

- [x] 0. Plan (this list) and draft pull request
- [x] 1. `appearance` module: theme data (colour roles, fonts, shapes, meter style,
      effects), the three themes as embedded JSON, loader; every theme defines every
      value
- [x] 2. Contrast and status colours: WCAG contrast for every text/background pair,
      status colours apart in lightness, derived colours
- [x] 3. Animation settings: levels, per-effect switches, reduced/off rules, system
      reduce motion, costs and total load, user-setting persistence
- [x] 4. Bundled fonts (OFL), `docs/THIRD_PARTY.md`, typeface loading
- [x] 5. LookAndFeel base and one per theme for JUCE widgets; live switching across
      windows; theme stored in the user settings; UI test target
- [x] 6. Shared animation clock, window visibility, system reduce motion, cache of
      precomputed images
- [x] 7. Arrange view themed: transport bar with logo, bottom status bar, track
      headers, input controls, ruler, lanes, clips, waveforms, playhead, loop, meters
- [x] 8. Mixer (strips, faders, pan, inserts, sends, buses), effect editors (generic,
      EQ curve, compressor gain reduction), automation lanes themed
- [x] 9. Dialogs and alerts themed (export, audio settings, latency, recovery,
      themed alert windows); no colour or font literals outside the LookAndFeels
- [x] 10. Animations: each theme's own and the shared ones (meters, record pulse,
      panel transitions, theme crossfade)
- [x] 11. View > Theme (Cmd+1/2/3), theme previews panel; View > Animations panel,
      Shift+Cmd+A
- [x] 12. UI tests: every theme paints every component; switching themes leaves the
      project and the audio unchanged; the clock stops when off or hidden
- [x] 13. Benchmark: UI frame time and CPU per theme and animation level with a large
      project (Release), `docs/PERFORMANCE.md`
- [x] 14. Screenshots and visual checks in `docs/LISTENING_TESTS.md`; version 0.5.0
- [x] Visual checks (`docs/LISTENING_TESTS.md`): all 15 passed on macOS, 2026-11-03

Phase 5 decisions (agreed before starting):

- Neon Grid: background #07060B, panels #0E0C17 and #0A0912, lines #221E36, text
  #E9E6FF, secondary #8F8AAE; accents cyan #00F0FF, magenta #FF2BD6, yellow
  #F8F32B, violet #9D7BFF. Chakra Petch (interface), JetBrains Mono (numbers and
  times). Rounded corners 3 to 6 px, neon glows on active elements. Meters a
  cyan-yellow-magenta gradient. Own animations: scrolling scanlines, flickering
  logo, pulsing playhead.
- Acid Terminal: background #0B0D08, panels #12150E, lines #2A3020, text #EDEFE6,
  secondary #949A80; accents acid yellow #D4FF00, red #FF3B30, light blue #7CE0FF.
  Space Grotesk (titles), IBM Plex Mono (everything else). Sharp corners, 2 px
  borders, terminal-style labels, a prompt-style status bar. LED segment meters.
  Own animations: scrolling hazard stripes, logo glitch, blinking status-bar cursor.
- Synth Chrome: background #0F0820, panels #140B2A, #180E30 and #241645, lines
  #2E2050, text #F2EAFF, secondary #A397C4; accents orange #FF8A33, violet #B07CFF,
  pink #FF3D7F, turquoise #5CE1E6. Michroma (titles and displays), Rajdhani
  (interface). Corners cut at 45 degrees, arc pots for pan. Meters a
  violet-orange-pink gradient. Own animations: perspective grid scrolling under the
  timeline, playhead trail, chrome sweep on the logo.
- Data: a new module `appearance/` (`daw::appearance`, juce_core only, no GUI): the
  themes as embedded JSON read into typed values, contrast maths, animation settings
  and their rules, preference serialisation. Components draw only through their
  theme's LookAndFeel; no colour or font literals in components (checked by a test).
- Colours the palettes lack (text on accents, control borders, disabled text, status
  variants) are derived from the palette (lighter or darker mixes) and documented.
  Grid lines and separators are decorative and exempt from the 3:1 rule, as in WCAG;
  so are disabled controls.
- Contrast: text at least 4.5:1 on its background; large text and graphic elements
  at least 3:1. Status colours (record, mute, solo, clip, active automation): every
  pair at least 10 apart in CIELAB lightness (L*), each at least 3:1 on its
  background.
- Shortcuts: Cmd+1/2/3 select the themes; Shift+Cmd+A switches animations off, and
  again back to the previous level. The previews and animation panels have no
  shortcut.
- Effects and their switches: moving backgrounds = scanlines (Neon), a hazard-stripe
  band under the transport, faster and red while recording (Acid), perspective grid
  (Synth); glitch = the logo's flicker, glitch or chrome sweep; cursor glow = pulsing
  playhead (Neon), blinking status-bar cursor (Acid), playhead trail (Synth);
  animated meters = a glow on the level (Neon, Synth), LED afterglow (Acid) (off:
  meters still show level and peak, whose fall is the meter's own ballistics); record pulse = the Rec button and recording clips;
  panel transitions = the mixer sliding, panels fading, a crossfade on theme change.
  "Reduced" turns off moving backgrounds, glitch and transitions.
- One animation timer at 30 Hz, stopped when nothing animates, at level Off, or when
  the window is minimised, invisible or (macOS) fully covered; the functional 60 Hz
  refresh (meters, playhead, status) stays separate. Only changed areas repaint;
  glows and backgrounds are images rebuilt on theme or size changes only.
- System "reduce motion" (macOS, Windows, GNOME on Linux), followed by default,
  caps the level at Reduced.
- Themed: context menus, the menu bar on Windows and Linux, alerts and dialogs
  (native message boxes become themed alert windows). Native: the macOS menu bar,
  file choosers and the title bar.
- Layout: a status bar at the bottom in every theme (the transport's status line
  moves there; a prompt in Acid Terminal); a "DAW" logo at the left of the transport
  in the theme's title font (MIC IN STATION since the rename, Phase 8).
- Fonts: static TTF files in the repository (at most two weights per family), from
  google/fonts and the upstream releases of JetBrains Mono and Space Grotesk; OFL
  texts next to them, in `docs/THIRD_PARTY.md` and in the app bundle.
- UI tests: a `daw_ui_tests` target in CTest on all five jobs (under `xvfb-run` on
  Linux if a display is needed).
- Benchmark project: 64 tracks and 4 buses, an EQ, a compressor and a send on every
  track, automation on volume and two parameters; a 1600x1000 window with the mixer
  open, playing; 20 s per combination.
- Screenshots are not committed (`build/screenshots/phase5/`).

Phase 6 (done, released as v0.6.0): MIDI and instruments. MIDI tracks with MIDI
clips on the timeline (create, move, trim, duplicate, delete); a piano roll (draw,
move, resize and delete notes, velocity, multiple selection, grid and snap,
quantisation with value and strength, transposition, a preview of the note being
drawn); MIDI input from devices with monitoring of armed tracks and MIDI recording
with Phase 3's count-in, punch and metronome (one undo step per recording); built-in
instruments (a polyphonic subtractive synth, a sampler, a drum sampler with pads) at
the start of the track's chain, so Phase 4's inserts, sends, automation and delay
compensation apply to MIDI tracks and instrument parameters are automatable; pitch
bend, mod wheel, sustain, aftertouch and any CC as lanes under the piano roll; import
and export of standard MIDI files (type 0 and 1); project format version 5 with a
migration from version 4. Out of scope: external plugins, MPE, MIDI clock and
external sync, arpeggiator, step sequencer, score editor, mobile UI, MIDI output to
devices, loop/take/merge recording, swing, presets.

- [x] 0. Plan (this list) and draft pull request
- [x] 1. MIDI events and the instrument interface: `fx::Effect` takes sample-exact
      events, `EffectInstance` delivers them (note-offs and reset on bypass and
      removal); a test instrument
- [x] 2. MIDI in the arrangement and the mixer: notes and controllers in samples per
      track, the instrument first in the chain, note-on and note-off on the exact
      sample for any block size, at clip edges and in loops; controller chase
- [x] 3. No hanging notes: stop, pause, seek, loop, new arrangements (notes reconciled
      by identity), mute and solo, bypass, removal, rate changes; export equals
      real-time playback with instruments and automation
- [x] 4. MIDI input in the engine: lock-free timestamped queues per device, time to
      sample, monitoring of armed tracks, preview notes, note-offs when a track stops
      listening; simulated MIDI device for tests
- [x] 5. MIDI recording in the engine: what was heard (history, output latency and
      delay compensation), count-in, punch, metronome; exact ticks with a known latency
- [x] 6. Project format version 5: track type, instrument, MIDI input and channel; MIDI
      clips with notes and controller lanes; grid with 1/64 and triplets; migration
      from version 4
- [x] 7. Undoable edits: MIDI tracks, MIDI clips (create, move, trim, duplicate,
      delete; duplicate audio clips too), notes (add, move, resize, delete, velocity,
      transpose) and controller events
- [x] 8. Note editing in the controller: quantisation (value, strength, ends), snap,
      selection, hit tests, drag rules, transposition, `PianoRollViewport`
- [x] 9. Controller: MIDI tracks in the arrangement (clip overlaps and edges,
      controller steps), instrument instances, sample loading, preview, MIDI inputs
- [x] 10. MIDI recording in the controller and the app: armed MIDI tracks with the
      audio ones in one "Record" step, handles, punch, discard; MIDI devices in
      `AudioDeviceHost`
- [x] 11. Subtractive synth: band-limited wavetable oscillators, resonant SVF, two
      envelopes, LFO, glide, preallocated voices and stealing
- [x] 12. Sampler: samples in memory, interpolated pitch, envelope, loop
- [x] 13. Drum sampler: 16 pads, choke groups
- [x] 14. Standard MIDI files: import and export, type 0 and 1, round trips
- [x] 15. Benchmark: cost per voice of each instrument, voices per budget (Release)
- [x] 16. Desktop UI: MIDI tracks in the arrange view (headers, MIDI clips with their
      notes), the instrument slot in the mixer, new colour roles in the three themes
- [x] 17. Desktop UI: piano roll (keyboard, notes, grid, selection, velocity,
      quantisation, transposition, preview)
- [x] 18. Desktop UI: controller lanes (pitch bend, mod wheel, sustain, aftertouch, CC)
- [x] 19. Desktop UI: instrument editors (grouped generic synth editor, sampler and drum
      pad views), MIDI settings, MIDI import and export in the menus
- [x] 20. UI tests of the new components in every theme; listening tests and files
      for Phase 6 (`docs/LISTENING_TESTS.md`); version 0.6.0
- [x] Listening tests (`docs/LISTENING_TESTS.md`, checks 84 to 103): passed on macOS,
      2026-11-05, apart from two faults: a preview note left sounding after fast drags
      in the piano roll (check 87, fixed in Phase 7) and the synth clipping at full
      resonance (check 92, fixed in bbdbd64)

Phase 6 decisions (agreed before starting):

- Note positions are ticks (as audio clips); a tempo change keeps notes at their time
  position, like audio. Overlapping MIDI clips on a track: the one on top covers the
  ones below (as audio). A clip's notes are relative to its content: trimming its
  start hides notes, extending it reveals them; a note plays if it starts inside the
  clip and ends at the clip's end at the latest.
- Starting playback in the middle of a note does not play it (no note chase);
  controllers are chased (the value at that point is sent first). At the end of a
  clip that changed them, controllers return to their rest values: pitch bend centre,
  CC7 and CC11 127, every other CC and aftertouch 0. Controller events are steps
  inside their clip.
- No hanging notes: the engine keeps a table of the notes sounding on each track and
  sends their note-offs itself (never relying on CC123); stop, pause, seek, the loop's
  wrap, mute/solo (a track not heard plays no notes), bypass and removal of the
  instrument send note-offs; a new arrangement keeps unchanged notes sounding, ends
  removed or moved ones at once and gives shortened ones their new end. A key struck
  again while sounding gets a note-off first. At one sample: note-offs, controllers,
  note-ons.
- Instrument tails ring on after stop, as effect tails do.
- Instrument interface: `fx::Effect` with events in `ProcessBlock` (note on/off with
  note id, channel, key, velocity 0..1; controller, pitch bend, channel pressure
  normalised), mapping one to one onto VST3 event lists, CLAP note/MIDI events and AU
  MIDI events; exact for MIDI 1.0, ready for MIDI 2.0 resolution. The instrument is
  the first slot of a MIDI track's chain; its parameters are automated through the
  `effect:<id>:<parameter>` targets.
- Voices preallocated (up to 32 per instrument, plus spare voices for stealing).
  Stealing: the quietest releasing voice, otherwise the oldest; the stolen voice fades
  out over 3 ms on a spare voice while the new note starts on time.
- Instruments are independent of the host's block size: everything per sample or on
  a 16-sample grid counted by the instrument itself.
- MIDI input: every device enabled by default (also those plugged in later), switched
  off in Audio Settings; per-track input = all devices or one, all channels or one.
  Events are placed by their timestamps one audio block late (no jitter), as JUCE's
  MidiMessageCollector does. Monitoring: auto while armed, on, off; the live input is
  added to the clips' notes. Recording compensates the device output latency and the
  delay compensation (no manual offset: that one measures the audio round trip).
- MIDI recording: armed MIDI tracks record with the audio ones, one undo step
  ("Record"); the clip runs from the start (or punch in) to the stop (or punch out);
  notes from the count-in and before the punch stay hidden in the clip as handles;
  notes held at the stop end there. MIDI-only recordings do not need a saved project
  and are not recovered after a crash. No loop, take or merge recording.
- Piano roll: a lower panel instead of the mixer (E shows it; double-clicking a MIDI
  clip opens it). Click on empty space adds a note (length and velocity of the last
  note touched; at first one grid step and velocity 100), drag on empty space selects
  with a rectangle, drag a note to move it, its edges to resize it, double-click
  deletes, Alt+drag duplicates. Q quantises the selected notes (all if none) to the
  grid by default at 100 % strength, starts only unless "ends" is on; no swing. Up/down
  transpose by a semitone, Shift by an octave (refused beyond 0..127). The preview
  plays through the track while the mouse is down, and from the piano keys. Middle C
  (note 60) is C3.
- Lanes under the notes: velocity, then any of pitch bend, mod wheel (CC1), sustain
  (CC64), aftertouch and any CC by number. Click adds an event, drag moves it,
  double-click deletes it, Alt+drag draws a straight line of events.
- Built-in instruments follow pitch bend (range +-2 semitones by default, up to 24),
  mod wheel (vibrato), sustain, CC7 and CC11 (level); other CCs are saved, exported
  and delivered (for future plugins).
- Synth: two oscillators (sine, triangle, saw, square/pulse) and noise; band-limited
  wavetables (no harmonic above Nyquist by construction, adjacent tables crossfaded as
  the pitch moves), aliasing below -80 dB of the fundamental up to C8 at 44.1 and
  48 kHz; a linear trapezoidal SVF (low-pass 12 and 24 dB, band-pass, high-pass) with
  resonance, key tracking, envelope and velocity amounts; envelope 1 on the amplitude,
  envelope 2 on the filter and the pitch (attack linear to the peak in the set time,
  decay and release exponential, 60 dB in the set time); an LFO (free or synced) to
  pitch, filter, amplitude and pulse width; glide 0 to 2 s, poly, mono or legato; 1 to
  32 voices (16).
- Sampler: WAV or AIFF in memory (decoded on a worker thread), 8-point windowed-sinc
  interpolation with filtered copies for upward transposition, root key, transpose,
  fine tune, start, loop with crossfade, envelope, velocity. Drum sampler: 16 pads on
  notes 36 to 51 (General MIDI), each with a sample, level, pan, tune, decay and choke
  group. Sample files are kept relative to the project, like audio clips.
- Synth editor: the generic editor in sections; the sampler and the drum sampler have
  views of their own (waveform with loop and root key; pad grid).
- MIDI files: Cmd+I (or a drop) also imports .mid: one track per file track (and per
  channel when a track mixes several), named after it; channel 10 gets the drum
  sampler; positions in beats at the project tempo; an empty project first takes the
  file's tempo and metre; tempo changes, program changes, polyphonic aftertouch, SysEx
  and other meta events are left out and reported. File > Export MIDI File...
  (Alt+Cmd+E): every MIDI track, type 1 (or 0), 960 PPQ, names, channels, tempo,
  metre, notes and controllers.
- New MIDI track: Alt+Cmd+T, with the synth (two slightly detuned saws through a
  low-pass), every input, every channel, monitoring auto, channel 1. Cmd+D duplicates
  the selected clips right after themselves (audio too); Alt+drag copies; a
  double-click on an empty part of a MIDI track makes a one-bar clip.
- Benchmark: cost per voice of each instrument at 48 kHz and how many voices fit in
  the whole and half the budget with 128, 256 and 512-sample blocks.

Phase 7 (done, released as v0.7.0): external plugins. Effect and instrument
plugins in VST3 (Windows, macOS, Linux), AU v2 and v3 (macOS) and LV2 (Linux), through
adapters onto the Phase 4 and 6 effect and instrument interface, so chains, sends,
bypass, delay compensation, automation, MIDI, undo, export and Panic work as for the
built-in ones; scanning in a separate process with a blacklist for plugins that crash
or hang, incremental, with custom folders and a manual rescan; a plugin browser
(search, filters by format, type and manufacturer, favourites, drag onto tracks and
slots); plugin editors in their own windows, or the generic editor; plugin state
saved in the project, with a placeholder that keeps a missing plugin's state and
saves it unchanged; declared latency, tails, sample-rate and block-size changes,
mono and stereo layouts; project format version 6 with a migration from version 5.
First, two Phase 6 fixes: a preview note left sounding after fast drags in the piano
roll, and a Panic command. Out of scope: CLAP, sidechain, plugin presets,
multi-output plugins, ARA, the DAW as a plugin, running plugins in another process
while playing, MIDI effects, automation writing, mobile UI.

- [x] 0. Plan (this list) and draft pull request
- [x] 1. The stuck preview note: a test of fast drags (several key changes per block,
      the button released mid-way) that fails first; notes that end on the sample
      they start are not played; the preview keeps its notes
      (`controller::NotePreview`) and ends them on mouse up, a clip or track change
      and closing; stop, pause, bypass and mute end preview notes
- [x] 2. Panic: every instrument, built-in or plugin, ends its notes and voices;
      Transport > Panic (Shift+Cmd+.); listening checks for both Phase 6 fixes
- [x] 3. Plugin hosting in the build (VST3 everywhere, AU on macOS, LV2 on Linux),
      architecture rules, the SDKs' licences in `docs/THIRD_PARTY.md`
- [x] 4. Test plugins built from the SDKs (VST3 on every platform, AU v2 on macOS,
      LV2 on Linux), in CI too: gain, known latency, deterministic synth, crash on
      scan, hang on scan, NaN
- [x] 5. Plugin catalogue in the controller: descriptions, files, incremental changes,
      blacklist, folders, favourites, search and filters
- [x] 6. Out-of-process scanner (`daw_plugin_scanner`): parallel scans, timeouts,
      crashes and hangs blacklisted while the DAW carries on
- [x] 7. Plugin adapter in the engine (`fx::PluginEffect`): parameters, layouts,
      sample-exact MIDI, automation in sub-blocks, play head, latency, tail, NaN
      guard, time per block; plugin code left out of the real-time checks
- [x] 8. Plugin instances in the controller: loading and preparing off the audio
      thread, rate and block-size changes, latency changes, parameter changes from
      the plugin's editor, exports with instances of their own
- [x] 9. Project format version 6: plugins with their state and parameters,
      placeholders for missing plugins that keep everything; migration from version 5
- [x] 10. Session: inserting, removing, moving, bypassing plugins and parameter edits
      with undo; missing plugins; opening without plugins; the plugin that was
      processing at a crash
- [x] 11. End-to-end tests with the test plugins (hanging notes, export equals
      playback, state round trips); benchmark of the adapter's cost per block
- [x] 12. Desktop UI: plugin browser, plugins in the effect and instrument menus,
      Plugin Manager; themed
- [x] 13. Desktop UI: plugin editor windows (the plugin's or the generic editor),
      placeholders, slow-plugin and NaN warnings
- [x] 14. UI tests in every theme; listening tests for Phase 7 with the plugins
      installed on the Mac; version 0.7.0
- [x] Listening tests (`docs/LISTENING_TESTS.md`, checks 104 to 122): the phase was
      merged before them on 2026-11-08; the user reported them passed on macOS later
      that day

Phase 7 decisions (agreed before starting):

- Stuck preview note: the engine queued every preview command at the start of the
  next block, and the mixer sorts a block's events with note-offs before note-ons
  on the same sample; a note started and ended in one block (several key changes
  between two blocks during a fast drag, or a release right after) became off then
  on, the instrument host dropped the off (not a note it had given) and kept the
  note. Stop did not end it, since previews were only released when their track
  went away. Live notes that end on the sample they start are now not played at
  all, and the instrument host drops a note-on whose note-off it already refused
  on that sample.
- Panic (Transport > Panic, Shift+Cmd+.): held notes get their note-offs, plugins also
  get all notes off (CC123) and all sound off (CC120) on the 16 channels, built-in
  instruments reset their voices, the note tables (timeline, live, previews) are
  cleared; the transport goes on, and effect tails are left alone.
- Formats: VST3 (Windows, macOS, Linux), AU v2 and v3 (macOS), LV2 (Linux only).
  CLAP is postponed: JUCE 9.0.4 has neither CLAP hosting nor CLAP plugins, and the
  catalogue and the adapter do not depend on the format, so an adapter of our own
  (CLAP headers and clap-helpers) or JUCE's can come later. No VST2, LADSPA or ARA.
- Scanning: one child process per plugin file, up to 4 at once, 30 s timeout. A
  crash, a hang, a file without plugins or one that cannot load goes to the blacklist
  with its reason (Retry in the Plugin Manager; a modified file gets another chance).
  Incremental at launch, in the background (new or modified files by path, size and
  modification time; AU components by identifier and version); a manual rescan of
  one plugin or all. Default folders per format plus custom ones (VST3, LV2; AU
  comes from the system's registry). The catalogue lives in the user settings
  folder.
- Adapter: `fx::PluginEffect` over JUCE's `AudioPluginInstance` (the headless
  module, which `engine` may use). MIDI events reach the plugin on their exact
  samples. JUCE's hosting hands parameter values over at the start of a call only,
  so the adapter splits blocks at the exact sample of every automation point and,
  along ramps, every 32 samples on a grid counted from the plugin's reset, so the
  result does not depend on the device's block size. Changes from the user reach a
  plugin without the host's 20 ms ramp (plugins smooth their own).
- Threads: instantiation, state, editors, prepare and release on the message
  thread, process on the audio thread; nothing a plugin does while loading,
  scanning or opening its editor blocks the audio thread. Parameter callbacks may
  come from any thread: they reach the message thread through lock-free queues.
- Crashes while playing: plugins run in the DAW's process (no added latency, like
  most DAWs); AUv3 plugins already run in their own process (macOS). The app notes
  which plugin was processing when it crashed and offers to open the project with
  it switched off; File > Open Without Plugins. A process per plugin is left for
  later, behind the same `fx::Effect` interface.
- Slow plugins: the time of each call is measured; a plugin whose average exceeds
  50 % of the block's duration over a second, or that overruns a block, is flagged
  (slot, status bar, editor header); no automatic bypass. NaN or infinity: reset,
  silenced, reported, Reactivate, as for the built-in effects.
- Editor windows: on top of the DAW's windows, hidden while another app is active;
  position remembered per plugin in the user settings; a Plugin/Generic switch in
  the header, with Bypass, latency and CPU.
- Undo: every parameter gesture in a plugin's editor (or the generic one) is one
  step; preset loads and other changes inside the plugin that are not parameters
  are saved but not undoable. No automation writing (not planned yet).
- Layouts: tracks are stereo. Stereo to stereo, else mono to stereo, else mono to
  mono (mono input (L+R)/2, mono output on both channels); plugins needing more
  than two main channels are refused; sidechain (until Phase 13) and extra outputs off; MIDI effects
  and plugins' MIDI output are not supported.
- Exports use fresh instances with the state copied, prepared at the export rate in
  non-real-time mode; playback is untouched.
- Missing plugins: the placeholder keeps the reference, state, parameters and
  automation and saves them unchanged; an effect placeholder passes audio through,
  an instrument placeholder is silent.
- Project: a plugin is an effect of type "plugin" with its format, identifier, name,
  manufacturer and version, its state (Base64) and the parameter values the host
  set; format version 6.
- Browser: a panel left of the tracks (B, View > Plugin Browser) listing the
  built-in effects and instruments too; search, filters by format, type and
  manufacturer, favourites; drag onto a track (effects go last in its chain,
  instruments replace its instrument), a mixer slot (inserted there) or empty space
  (an instrument makes a MIDI track). File > Plugin Manager... (folders, rescan,
  blacklist).
- Test plugins are written against the formats' SDKs, not with JUCE (VST3 SDK, MIT,
  pinned; Apple's AudioUnitSDK, Apache 2.0; LV2 in C), so they build fast and
  behave like third-party plugins. AU test plugins are registered in the test
  process only, never installed; AU scanning is tested with Apple's built-in AUs;
  AUv3 is checked by hand.


Phase 8 (done, released as v0.8.0): distribution. Friends install and update the
DAW on macOS, Windows and Linux on their own: a tag `vX.Y.Z` makes GitHub Actions build
in Release, sign, package and publish a GitHub Release with notes generated from the
commits; a universal macOS app signed with Developer ID, notarised and stapled, in a
.dmg; a Windows installer (per user or for all users); a Linux AppImage; automatic
updates checked at launch (can be switched off), shown with their release notes,
installed with one click, signed with Ed25519 and verified before installing; crash
reports only with explicit consent, without personal data or project contents, plus a
local log and Help > Open Log Folder; an About window (version, commit, third-party
licences, links); a first launch that asks for the audio device, the theme and the
crash-report consent, nothing else. Compatibility: a network protocol version apart from
the project format, newer projects refused in the installed app, versioned user settings
with migrations. The pipeline works without any secret (unsigned builds, flagged). Out of
scope: networking and co-op (Phase 9), user accounts, payments, app stores, mobile UI,
Windows code signing until an account exists, ASIO.

- [x] 0. Plan (this list) and draft pull request
- [x] 1. Identity and build information: the `services` module and its architecture
      rules, `BuildInfo` (version with the tag's suffix, commit, date, signed or not),
      bundle id, app icon, `.dawproject` document type, `--version`,
      `model::networkProtocolVersion`, static MSVC runtime, libcurl loaded lazily on Linux
- [x] 2. Versioned user settings: `services::UserSettings`, migration from version 0
      (v0.7.0), newer settings read without being downgraded, the plugin catalogue's
      version, `--settings-dir`
- [x] 3. Local log: one file per session, rotation, the home folder masked; Help > Open
      Log Folder
- [x] 4. Signed update manifests: Monocypher (Ed25519), SHA-256, `update.json`, semantic
      versions, `daw_update_tool` (keygen, sign, verify)
- [x] 5. Update checks and downloads: stable and pre-release channels, check at launch,
      skipped versions, progress, cancel, verification
- [x] 6. Installing updates on each platform and relaunching
- [x] 7. Crash reports: sentry-native (inproc), consent, scrubbing, local reports and an
      upload queue, the crash marker chained; `docs/PRIVACY.md`
- [x] 8. Desktop UI: Help menu, About window with the licences, update panel (updates
      refused while recording), newer projects offering an update; themed, UI tests in
      every theme
- [x] 9. Desktop UI: first launch (output device, theme, consent); `--smoke-test` and
      `--update-test` for the release checks
- [x] 10. macOS packaging: hardened runtime, minimal entitlements, signing, notarisation,
      stapling, .dmg; ad-hoc signing without secrets; all of this Mac's plugins scanned by
      the hardened app
- [x] 11. Windows packaging: Inno Setup installer (per user or all users, Start menu,
      `.dawproject`, uninstaller); signing when the secrets exist
- [x] 12. Linux packaging: AppImage (pinned linuxdeploy and appimagetool), desktop file,
      icon, MIME type
- [x] 13. Release workflow: tag to GitHub Release (notes, checksums, signed `update.json`,
      debug symbols) on the three platforms; unsigned mode
- [x] 14. Release checks in the workflow: signatures, notarisation, Gatekeeper,
      install, launch, test project, newer project refused, clean quit, uninstall;
      updates end to end (a valid one installed; a bad signature, a tampered file and a
      downgrade refused)
- [x] 15. Licences and documents: LICENSE, README, `docs/THIRD_PARTY.md`,
      `docs/RELEASING.md` (accounts and secrets), `docs/PRIVACY.md`
- [x] 16. Trial release candidates (`v0.8.0-rc.1`, published 2026-11-08 by the workflow
      with every check green on the three platforms, unsigned, with a throwaway update
      key; `rc.2` and `rc.3` the same day, signed with the project's update key, their
      `update.json` checked against `DAW_UPDATE_PUBLIC_KEY`); practical tests in
      `docs/INSTALL_TESTS.md` (a fresh install on a Mac, the update from rc.4 to rc.5 that
      renames the app, the microphone, a friend on Windows); version 0.8.0
- [x] 17. Microphone permission: playing to an interface with inputs no longer makes macOS
      ask at launch (a JUCE patch: output-only devices in a stacked aggregate); macOS asks
      when a track first needs an input. The patch applies exactly or stops the configure;
      a report for JUCE is ready in `cmake/patches/README.md`; `v0.8.0-rc.4` carries it
- [x] 18. Renamed MICINSTATION: identity and the old name's data taken over; projects
      `.micin` (`.dawproject` still opens); copies of the old app update themselves to the
      new one on every platform; the logos MIC IN STATION; release workflow and documents.
      `v0.8.0-rc.5` published 2026-11-09 with every check green, the update from rc.4
      (DAW) included on the three platforms; on this Mac a copy of rc.4 from GitHub found
      it on the pre-release channel, installed it, and rc.5 renamed itself, took over the
      settings and passed the smoke test
- [ ] Practical tests (`docs/INSTALL_TESTS.md`): on the Mac (checks 1 to 16, rc.4 to
      rc.5) done by the user on 2026-11-09; on Windows (17 to 23, now rc.4 to v0.8.0)
      waiting for a friend to try the app. The phase was merged before them, at the
      user's request (the release workflow checks Windows installs and updates itself)

Phase 8 decisions (agreed before starting):

- Licences: JUCE is used under the commercial JUCE 9 licence, Starter tier (free up to
  US$20,000 of revenue in 12 months; then Indie or Pro). The project's own code is
  proprietary with its source visible on GitHub: the binaries are free to install and
  use; copying, modifying, redistributing or selling code or binaries is not allowed.
  Nothing under the GPL, AGPL or LGPL is linked into the app (the JUCE 9 EULA, section
  2.3, forbids what would put JUCE under an open-source licence). Copyright "tavanzz".
- Identity: product name "DAW" (working title), bundle id `io.github.tavanzz.daw`.
- New module `services/` (`daw::services`, non-GUI JUCE modules, Monocypher,
  sentry-native): build information, settings, log, updates, crash reports. Only `app`
  and `ui/desktop` use it; it uses no other module of ours.
- macOS: universal, macOS 12+, hardened runtime; entitlements: the app
  `com.apple.security.device.audio-input` and `com.apple.security.cs.disable-library-
  validation` (plugins from other developers), the scanner the latter only; more only
  if real plugins need it. Signed inside out with a secure timestamp; the app and the
  .dmg are both notarised and stapled. Without the Apple secrets: ad-hoc signatures.
- Windows: x64, Inno Setup; "only for me" (default, no UAC, updates without elevation)
  or "for all users"; Start menu, optional desktop icon, `.dawproject` association; the
  uninstaller keeps settings and projects. Static MSVC runtime. Not signed until an
  account exists (SSL.com IV + eSigner is prepared: secrets `SSLCOM_*`); SmartScreen
  asks friends to confirm ("More info", "Run anyway"), and Smart App Control blocks it.
  No ASIO (it needs Steinberg's agreement): WASAPI.
- Linux: an x86_64 AppImage built on Ubuntu 24.04 (glibc 2.39), static runtime (no
  libfuse2), no sandbox; libcurl is loaded lazily (`JUCE_LOAD_CURL_SYMBOLS_LAZILY`), so a
  system without it starts and only has no network. Not Flatpak (host plugins invisible
  without overrides, rtkit in the sandbox), not .deb (one distribution family, updates
  need sudo).
- Updates: our own updater, not Sparkle or WinSparkle (one mechanism tested in CI on the
  three platforms, themed). Each release has an `update.json`: a payload (version, date,
  notes, per platform the file, size and SHA-256) and its Ed25519 signature (Monocypher);
  the public key is compiled into the app. Stable channel: the latest release's
  `update.json` (`releases/latest/download/`, no API); "Include Pre-releases" (off) asks
  the releases API. Tags `vX.Y.Z` are releases, `vX.Y.Z-rc.N` pre-releases. Checked at
  every launch in the background (Help switch), never offered while recording or
  exporting; "Update Now" (one click, after offering to save), "Later", "Skip This
  Version". Refused: a bad signature, another size or hash, a version not newer. macOS:
  the .dmg is mounted, the new app must carry the running app's Team ID (when signed),
  the bundle is replaced, the app relaunched; when its folder cannot be written (or it
  runs from the .dmg) the .dmg is opened with an explanation. Windows: the installer runs
  silently in the same mode and folder and relaunches the app. Linux: the AppImage
  replaces itself. Without the update key the workflow signs with a throwaway key: such
  builds find updates but send the user to the releases page.
- Crash reports: Sentry, EU region (Frankfurt), free Developer plan; sentry-native with
  the inproc backend (a stack walk, no memory dump) and a transport of our own. A report
  is always written locally (into the log folder, scrubbed); it is sent only with the
  consent given at first launch (Help switch) and only by builds with a DSN. Sent: app
  version and commit, OS and architecture, the signal, the stack (addresses and modules,
  the home folder replaced by `~`), the plugin running at the crash. Not sent: user,
  computer name, breadcrumbs, files or project names, sessions; IP addresses not stored
  (a Sentry project setting).
- Local log: macOS `~/Library/Logs/DAW/`, Windows `%APPDATA%\DAW\Logs`, Linux
  `~/.config/DAW/Logs`; one file per session, the last 20 kept, at most 4 MB each; the
  home folder masked; written from the message thread and worker threads only.
- First launch: three pages, only those not decided yet: audio output (device, rate,
  buffer, Test; no inputs, so no microphone prompt), theme (the three previews, applied
  live), crash reports (Send / Don't Send, neither preselected; absent without a DSN).
  Settings migrated from v0.7.0 already have a device and a theme.
- Settings: `settingsVersion` 1; the migration from 0 gathers the latency offsets into
  one JSON object and adds the first-launch state, update and crash-report preferences.
  Settings from a newer version are read as far as understood, unknown keys kept, the
  version never lowered. A newer `Plugins.json` is rebuilt by a scan (it is a cache).
- Network protocol: `model::networkProtocolVersion` 1, apart from the project format;
  for now two apps are compatible only with the same version.
- About: version, commit, date, platform, project format, protocol and settings
  versions, signed or not; the licence; the third-party licences shipped in the app;
  links to the repository, the releases and the privacy notes; Steinberg's VST
  trademark. On macOS "About DAW" and "Check for Updates..." are in the app menu.
- Release notes: the subjects of the commits (merges left out) since the previous final
  tag (for a release candidate, since the previous tag), checksums, and a warning when
  something is unsigned. The update panel shows the same notes.
- Without secrets the workflow still publishes (macOS ad-hoc, Windows unsigned,
  throwaway update key) and says so in the notes and the run summary; CI stays green.
- Pipeline trials: tags `v0.8.0-rc.N` from the branch make public pre-releases, which
  the stable channel ignores; tags of failed attempts (no release) are deleted.
- The rename (agreed 2026-11-09, before v0.8.0): "MICINSTATION" in capitals wherever the
  name shows (menus, windows, About, installers, folders, files, notes), lowercase in
  identifiers (`io.github.tavanzz.micinstation`); the logos split it MIC IN STATION. The
  update id, the key pair, the secrets, the repository, namespaces and targets keep "daw".
  Windows keeps its AppId (one entry in Installed apps); copies updated from the old name
  stay in their folder (`Programs\DAW`), new installations go to `Programs\MICINSTATION`.
  Projects: `.micin` (`.dawproject` is also the extension of Bitwig's DAWproject format);
  `.dawproject` files still open everywhere, Save keeps a file where it is, new projects and
  Save As use `.micin`. Settings are copied (the old copy stays), logs and crash reports
  moved. macOS asks for the microphone once more (a new bundle id).
- Accounts and secrets are created by the user (`docs/RELEASING.md`): the update key
  (`DAW_UPDATE_PRIVATE_KEY`, variable `DAW_UPDATE_PUBLIC_KEY`), Apple
  (`MACOS_CERTIFICATE_P12`, `MACOS_CERTIFICATE_PASSWORD`, `MACOS_NOTARY_KEY_P8`,
  `MACOS_NOTARY_KEY_ID`, `MACOS_NOTARY_ISSUER_ID`), Sentry (`SENTRY_AUTH_TOKEN`,
  variables `SENTRY_ORG`, `SENTRY_PROJECT`, `DAW_SENTRY_DSN`), later SSL.com
  (`SSLCOM_USERNAME`, `SSLCOM_PASSWORD`, `SSLCOM_CREDENTIAL_ID`, `SSLCOM_TOTP_SECRET`).

Phase 9 (in progress): co-op, first stage (a lock per track). Two or more people
work on the same project from different computers. Audio never travels: each copy of
the app plays the project it holds; only changes, presence and audio files go through
a small connection server. The host opens a project in co-op and gets an invite (a
code and a link); others join with a name and the code; the host can remove a
participant and close the session. Presence: the participants with their colours,
their cursors, selections and playheads on the timeline and in the piano roll, and
which track each one looks at. Every controller transaction (the undo steps) reaches
everyone in one order, so every copy of the project stays identical. Whoever starts
editing a track (clips, notes, mixer, effects, automation) locks it; global changes
(tempo, metre, loop, tracks added or removed) take the project lock; locks go after a
while without edits or after a disconnection. Undo is personal. Recordings and imports
are uploaded in the background, identified by the SHA-256 of their content, resumed
after an interruption; their clips show as incoming meanwhile. A missing plugin shows
the Phase 7 placeholder with a warning and keeps its state. "Play for Everyone" starts
every follower from the same place at the same moment (clock offsets estimated). Who
drops out comes back on their own, nothing lost or applied twice. Server in C++ in this
repository (TLS, invite codes, limits, no project data in its logs), a Docker image and
`docs/SERVER.md`, a local mode for free tests. Out of scope: editing the same track at
once (second stage), chat and voice, playing live together, user accounts, offline
work merged later, the mobile UI.

- [x] 0. Plan (this list) and draft pull request
- [x] 1. Project changes as data (model): changes captured from the ValueTree with
      their values before and after, addressed by ids, applied, inverted and checked;
      scopes (track, bus, master, project), personal settings, file paths relative to
      the copy, id ranges per participant, the children each node type allows
- [x] 2. Protocol (`coop`): exact binary encoding of values, trees and changes, every
      message, the handshake (protocol and project format versions, clear refusals); a
      golden test of the bytes
- [x] 3. TLS transport (`net`): Mbed TLS 4.1 LTS pinned, TLS 1.3, the server's own
      ECDSA certificate and its fingerprint pinned by clients, frames, timeouts,
      keepalive; a simulated network (delay, loss, duplicates, reordering,
      disconnections, a virtual clock)
- [x] 4. Server logic (`server`): rooms, the authoritative project, one order,
      validation (locks, values before, ids, schema, recordings in progress), locks with
      timeout and grace, participants (colours, removal, closing, host role), invites and
      rejoin tokens, a log of changes and snapshots, storage on disk, limits and rate
      limits, logs without project data
- [x] 5. Client sync (`coop`): pending changes applied at once, rolled back when
      refused, sent again without duplicates, catch-up after a disconnection, personal
      undo; convergence of 2 to 5 simulated clients with thousands of random edits over
      a lossy, reordering network, byte for byte
- [x] 6. Files: SHA-256, transfers in chunks on a second connection, resumed, never
      twice, the server's store with quotas, hashes checked
- [x] 7. Clocks and the shared transport: offsets estimated, playback started at an
      exact moment by the engine (output latency included), follow or listen alone
- [x] 8. Controller: `Session` edits go through the locks, remote changes take the
      local path (tree, snapshot to the engine), personal undo and settings, the co-op
      copy (hosting collects its files, joining downloads them), imports and recordings
      uploaded, incoming clips; real-time checks while changes arrive from the network
- [x] 9. Controller: plugins (the lock holder's state, editors of locked tracks, missing
      plugins), presence, rules while someone records
- [x] 10. The server program and Docker: `micinstation-server` (local mode), a
      multi-architecture image published by the release workflow, a CI job that builds it
      and connects to it, `docs/SERVER.md`
- [x] 11. Desktop UI: the Co-op menu and windows (host, join, invite, participants,
      remove, close, leave, host role), the connection in the status bar, participant
      colours in the three themes
- [x] 12. Desktop UI: presence on the timeline and in the piano roll, locks on tracks,
      strips and editors, incoming clips, plugin warnings, Play for Everyone, Follow
- [x] 13. App: `micinstation://` links, co-op settings, rejoining after a restart, two
      copies of the app on one computer
- [x] 14. Benchmark: bandwidth and delay of a typical session (`docs/PERFORMANCE.md`)
- [x] 15. UI tests in every theme, documents, practical tests in
      `docs/LISTENING_TESTS.md` (two copies on one Mac with a local server, then a
      friend far away); version 0.9.0
- [ ] Practical tests (`docs/LISTENING_TESTS.md`, checks 123 to 143): two copies on the
      Mac with a local server (123 to 137), then a friend far away (138 to 143), waiting
      for the user

Phase 9 decisions (agreed before starting):

- Sync model: an authoritative server puts every transaction in one order. A client
  applies its own edits at once and sends them; the server checks them against its copy
  of the project and sends them on to everyone; a refused one (two people taking the same
  free track at the same moment) is rolled back by its author. Locks make accepted
  changes touch disjoint parts of the project, so no CRDT or operational transformation
  is needed in this stage.
- Changes are data in `model`: set a property, insert, remove or move a child, each
  addressed by ids (never by position where an id exists) and carrying the value before
  and after; binary values (notes) travel as the changed range. The server accepts a
  change only if its value before equals what it holds, so a divergence cannot go
  unnoticed. Ids come from a range per participant (still "the largest + 1", within the
  range), so two people never make the same id.
- Server: C++20 in this repository (`server/`), reusing `model` (and only JUCE's core,
  events and data structures) to keep the authoritative copy, validate every transaction
  and give joiners the whole project. Not a relay in another language (no validation, the
  project's rules twice).
- Network: TLS 1.3 with Mbed TLS 4.1 LTS (Apache 2.0) on clients and server, pinned by
  SHA-256; our own binary protocol over TCP; port 443 on a rented server, 7443 locally;
  one connection for changes and presence, a second for files. The server makes its own
  certificate; the invite link carries the fingerprint of its key, which clients check
  (no domain, no renewals).
- Hosting sessions: only with the server's host key, which its owner hands to friends in
  a "server link". Invites: a 10-character code, valid 24 h, reusable, revocable; a
  `micinstation://` link; a rejoin token per participant. 10 failed attempts from one
  address in 10 minutes block it for 15 minutes.
- Locks: a track (clips, notes, mixer, effects, instrument, sends, automation), a bus,
  the master, the project (tempo, metre, loop, adding, removing and ordering tracks and
  buses). Taken by the first edit; released after 30 s without edits or 30 s after a
  disconnection; held during a gesture and a recording. A global change that touches a
  track someone else holds is refused.
- Gestures (drags) are sent every 100 ms while they last, so others see a fader move;
  they stay one undo step.
- Personal settings, outside the shared project: arm, input and monitoring, MIDI input,
  metronome, count-in, punch, recording format, snap and grid, solo. Everything else is
  shared, mute and the loop included.
- Undo undoes only one's own transactions; it is refused, with a message, when someone
  else changed the same objects since or holds the track.
- Files: SHA-256; `Audio/<participant number>/` in the co-op copy; sent as they are (no
  compression); a transfer resumes where it stopped.
- Plugins: the Phase 7 placeholder and a warning naming the plugin. The lock holder's
  plugin state (other than parameters) is sent 1 s after its last change and when the
  lock goes. Changes in the editor of a plugin on a track someone else holds are undone,
  with a warning.
- Shared transport: Play for Everyone and Stop for Everyone (Co-op menu); "Follow the
  Shared Transport" on by default; playback starts about 0.3 s after the command (later
  on a slow network), output latency compensated; no continuous drift correction; never
  interrupts a recording.
- While someone records, nobody changes the tempo, the metre or the structure of effect
  chains (it would change the latency).
- Disconnections: rejoining is automatic; pending changes are sent again, never applied
  twice; while reconnecting one goes on with the tracks one holds; after 30 s the copy is
  read-only until rejoined.
- The host dropping out: the session goes on (the server holds the reference copy);
  removing participants, inviting and closing wait for the host; the host can hand the
  role over.
- Reference copy: the server's. Everyone has a complete local copy kept up to date in
  `Documents/MICINSTATION/Co-op/<project>/`, which opens on its own ("Save a Copy As..."
  makes an ordinary project of it). Hosting makes the co-op copy and leaves the original
  untouched. Closing a session deletes it from the server; sessions nobody joins for 30
  days are deleted.
- Hosting: a Hetzner Cloud CAX11 (EU, about 5-6 EUR a month with IPv4) by default; Fly.io
  (about 6 USD a month) or one of us at home (free, port forwarding) are the alternatives.
  The server ships as a multi-architecture Docker image on ghcr.io, made by the release
  workflow, and builds from source for the local mode. Not inside the app.
- Limits: 8 participants per session, 20 sessions, 20 GB per session and 100 GB in all,
  64 connections (all configurable). The server logs random ids, numbers, sizes and
  errors: no names, contents or addresses.
- Presence: cursor, selection, playhead and the track looked at, at most 20 times a
  second; the server gives each participant a colour.
- Network protocol version stays 1 (no release ever used the network); every change
  from v0.9.0 on bumps it. The project format stays 6: co-op data lives in `.coop/` next
  to the copy (version 7 with a migration only if that proves necessary).
- Accounts and server access are the user's: the Hetzner account and server, making the
  image's package public on GitHub, handing out the server link (`docs/SERVER.md`).

Phase 10 (in review): work kept safe, clip editing, export. A recovery copy written
while working and backups of earlier saves; splitting, cutting, copying and pasting
clips and notes; clip gain, fades and crossfades; MP3 and FLAC import; FLAC, stem and
MP3 export. Out of scope: track reordering and colours, groups, sidechain, normalise,
reverse, consolidate, loop recording.

- [x] 0. Plan (this list) and draft pull request
- [x] 1. Recovery copy: written every 60 s while there are changes, offered after a crash
- [x] 2. Backups of earlier saves in `Backups/`
- [x] 3. Split clips at the playhead; a split clip sounds bit for bit as before
- [x] 4. Cut, copy and paste clips and notes
- [x] 5. Clip gain and fades: project format 7, network protocol 2, engine
- [x] 6. Clip gain and fades in the desktop UI
- [x] 7. Crossfades between overlapping clips
- [x] 8. MP3 and FLAC import
- [x] 9. FLAC export
- [x] 10. Stem export
- [x] 11. MP3 export
- [x] 12. UI tests in every theme, documents, listening tests, version 0.10.0
- [ ] Listening tests (`docs/LISTENING_TESTS.md`, checks 144 to 153), waiting for the user

Phase 10 decisions (agreed before starting):

- `phase-10` starts from `phase-9` and merges after it.
- The recovery copy is a file of its own: the user's project changes only on Save. None
  while recording (the takes have their journal) nor for co-op copies (they save
  themselves). Projects never saved have one too.
- Backups: the last 10.
- A MIDI note crossing a split is cut at the split.
- Clip gain: silence to +24 dB.
- Crossfades: constant power, one shape.
- MP3 import is converted to WAV in the project's folder (the project is saved first).
- Stems: a file per track and per bus, without the master's effects, all the same length.
- MP3 export: 320 kbps by default (128, 192, 256, 320), 44.1 or 48 kHz, written by a
  separate `lame` program shipped with the app (LGPL: never linked), with its licence
  and sources.
- Shortcuts: S split, Cmd+X/C/V.

The second block (approved 2026-12-23): Phase 11 the browser of samples, kits and presets;
12 loop recording with takes; 13 mixer groups and sidechain; 14 automation recording
(touch and latch) and MIDI learn (mappings in the user settings); 15 time stretching
(Signalsmith Stretch, MIT, pitch unchanged). Each has its own branch and draft PR, on the
one before.

Phase 11 (in review): browser of samples, kits and presets. The user's own folders of
audio files, searched and auditioned, dragged onto tracks, the sampler and the drum pads;
presets of instruments and effects, plugins included; a drum kit we generate. No project
format or protocol change. Out of scope: tempo and key detection, stretching loops (Phase
15), third-party content.

- [x] 0. Plan (this list) and draft pull request
- [x] 1. Sample library: folders, listing on a worker thread, search, favourites
- [x] 2. Audition in the engine
- [x] 3. Presets: files, saving and loading as one undo step, plugins' state
- [x] 4. Factory kit and presets
- [x] 5. Desktop UI: browser pages, drag and drop, preset menus
- [x] 6. UI tests in every theme, documents, listening tests, version 0.11.0
- [ ] Listening tests (`docs/LISTENING_TESTS.md`, checks 154 to 162), waiting for the user

Phase 11 decisions:

- Folders are chosen by the user and kept in the user settings; no third-party samples.
- Loops play at their original speed.
- Presets are files of their own (`.micpreset`) in the settings folder, for built-in
  instruments and effects and for plugins (their state). A kit is a drum sampler preset
  with its samples copied beside it. Projects never refer to files inside the app.
- Audition plays through the output after the master, never exported or sent to co-op
  participants; not while recording or measuring latency.

Phase 12 (in review): loop recording with takes. Recording with Loop on goes round the
loop; every pass is a take in one clip, and one of them plays. Audio and MIDI. Out of
scope: comping (a clip made of parts of several takes), takes added to an older clip.

- [ ] 0. Plan (this list) and draft pull request
- [x] 1. Engine: a recording that loops, its range frozen for the whole recording
- [x] 2. Model: a clip's takes, project format 8, network protocol 3
- [x] 3. Session and recovery journal: takes from a looped recording, choosing one
- [x] 4. Desktop UI: drawing while recording, the take tag and menu
- [x] 5. UI tests in every theme, documents, listening tests, version 0.12.0
- [ ] Listening tests (`docs/LISTENING_TESTS.md`, checks 163 to 169), waiting for the user

Phase 12 decisions:

- Loop on, punch off and a loop region: recording loops. With punch on it stays linear,
  as before. (This replaces Phase 3's "recording is linear" for that case.)
- A looped recording starts at the loop start, after the count-in if there is one.
- One file per track (and one MIDI content), recorded straight through: a take is an
  offset into it. Choosing a take moves the clip's offset by the distance between the
  two, so trims and splits are kept; it is one undo step.
- Stopped during the first pass: an ordinary clip. Otherwise the last complete pass is
  chosen and a partial last pass is kept as a take too.
- The range does not follow edits of the loop made while recording (by anyone).

Phase 13 (in review): mixer groups and sidechain. A bus can be a group: tracks go into it
instead of the master, and it has mute and solo. The built-in compressor, then plugins, can
be keyed by another track. Out of scope: groups inside groups, buses sending to buses or to
groups, a bus as a sidechain source.

- [x] 0. Plan (this list) and draft pull request
- [x] 1. Model: bus kind, a track's output, group solo, an effect's sidechain source;
      project format 9, network protocol 4
- [x] 2. Groups in the arrangement and the mixer
- [x] 3. Audibility (one rule for mute and solo) and stems
- [x] 4. Sidechain in the engine for the compressor, latency aligned
- [x] 5. Session and co-op: editing, cycles, removal, recording, presets
- [x] 6. Desktop UI: group strips, output and sidechain menus
- [x] 7. Sidechain for plugins
- [x] 8. UI tests in every theme, documents, listening tests, version 0.13.0
- [ ] Listening tests (`docs/LISTENING_TESTS.md`, checks 170 to 177), waiting for the user

Phase 13 decisions:

- A group is a bus of kind "group"; an aux bus stays as it is. A track's output is the
  master or a group (never an aux bus); sends go only to aux buses, from tracks only.
  Nothing nests. A grouped track's post-fader sound goes to its group and not to the mix.
- A track is heard when it is not muted, its group is not muted, and no track or group is
  soloed, or it or its group is. A track that is not heard sends nothing. Group solo is
  personal, like track solo.
- A group's stem stands for its members' stems, so that the stems still add up to the mix.
- Sidechain: the key is a track, tapped after its inserts and before its fader. Muting it
  silences the key; soloing something else does not. It is rendered even when it is not
  heard. Delay compensation lines the key up with the audio at the compressor's slot,
  delaying whichever is early. A choice that would make a cycle is refused (and, when two
  participants make one at once, broken the same way by every copy).
- Not while recording: changing an output or a sidechain (it can change latency).
- Presets leave the sidechain source out; loading one keeps the current source.


Phase 14 (in review): automation recording and MIDI learn. With writing on (Touch or
Latch), moving a control while the song plays writes it into its automation lane; a MIDI
controller's knobs and buttons can be assigned to controls and to the transport. No project
format or protocol change. Out of scope: the Write mode (which overwrites without a touch),
a mode per track, trimming curves, control surfaces (MCU), feedback to the controller.

- [x] 0. Plan (this list) and draft pull request
- [x] 1. Controller: what a written pass makes of a lane (pure functions, thinning)
- [x] 2. Session: write mode, passes for mixer controls and effect parameters, their curves
      held back while written
- [x] 3. Plugin editor gestures write too
- [x] 4. Desktop UI: the write switch, controls enabled while writing
- [x] 5. Engine: controller messages to the message thread, assigned ones kept from tracks
- [x] 6. Controller: assignments, learning, pickup
- [x] 7. Desktop UI: learn mode, the list of assignments, the user settings
- [x] 8. UI tests in every theme, documents, listening tests, version 0.14.0
- [ ] Listening tests (`docs/LISTENING_TESTS.md`, checks 178 to 186), waiting for the user

Phase 14 decisions:

- Writing is one switch for the app (Off / Touch / Latch), personal and not saved: a
  project opens with it off. Only one's own moves write, never a remote change or undo.
- A pass starts at the first move while playing, at the heard position. Touch ends it on
  release (a move outside a drag: half a second of song after the last one); Latch holds
  the last value until the transport stops. A loop wrap or a seek ends it, and it goes on
  as a new one.
- A pass replaces only the range it covered; the curve before and after stays. Still hands
  make flat stretches, and the points are thinned (0.5 % of the range). Each pass is one
  undo step. Writing switches the owner's automation to Read.
- While a target is written its curve is left out of the arrangement, so the hand is heard.
  A control with automation can be moved only while writing is on and the song plays.
- In co-op a pass checks the lock when it starts and when it is written; if someone else
  holds the track by then, it is dropped with a message.
- MIDI assignments are controller (CC) number and channel, from any device, kept in the
  user settings, and never reach the tracks. Targets do not name objects of one project:
  play, stop, record, loop; the master volume; volume and pan of the track at a position;
  a parameter of an effect or plugin kind (the one whose editor was last used, else the
  first in the project).
- Learning: switch it on, move the control on screen, then the knob. A knob takes over a
  control once it passes its value (pickup); a button acts when it goes past the middle.

Phase 15 (in review): time stretching. An audio clip can play slower or faster without
changing its pitch: by dragging its edge, or fitted to the project tempo. Signalsmith
Stretch (MIT, with its Signalsmith Linear, MIT). Out of scope: tempo or beat detection,
clips following later tempo changes on their own, warp markers, pitch shifting, stretching
MIDI (its notes already follow the grid when edited), stretching in the samplers.

- [x] 0. Plan (this list) and draft pull request
- [x] 1. The library in the build, licences; an offline stretch of a file (exact length,
      deterministic, first sample in place)
- [x] 2. Model: a clip's stretch, project format 10, network protocol 5
- [x] 3. Controller: the cache of stretched files, rendered on a worker thread; the
      arrangement, waveforms and export use them
- [x] 4. Session: stretching (offset, length, fades and takes scaled), fit to tempo
- [x] 5. Desktop UI: drag to stretch, the clip menu, clips being rendered
- [x] 6. UI tests, documents, listening tests, version 0.15.0
- [ ] Listening tests (`docs/LISTENING_TESTS.md`, checks 187 to 193), waiting for the user

Phase 15 decisions:

- Stretching is rendered offline into a file of its own, which the clip then plays like
  any other: the audio thread, splits, fades, takes, loops and exports are unchanged, and
  output stays independent of the block size. No stretcher runs in the audio callback.
- A clip's stretch is timeline time over file time, 0.5 to 2 (beyond that the library
  randomises phases), 1 = as recorded, written only when not 1. The clip's offset, length,
  fades and takes are timeline time, in the stretched audio: changing the stretch scales
  them, so the clip keeps playing the same part of the sound.
- The whole file is rendered, at its own rate, with a fixed seed, as 32-bit float WAV, in
  a cache in the settings folder keyed by the file's path, size, date and the stretch. The
  cache is never part of a project nor sent in co-op: each copy renders its own.
- Until a render is ready the clip is silent and says so; an export renders what it needs
  first.
- Fit to tempo takes the file as a whole number of bars (1, 2, 4, ... 64: of those giving a
  tempo from 70 to 180, the nearest to the project's) and stretches it to the project's tempo. A later tempo change
  leaves the clip as it is, as every clip.

