# Changelog: EmotionalSense-Metro

All notable changes to this project are documented here. The format is
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and the project
follows [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

Nothing derived from the game is ever published: no executable, no generated C,
no extracted data, no textures. Releases carry the launcher and the source; you
build the rest from your own disc.

Each version opens with a few plain lines for players (no flags, variables or
numbers): they become the release notes on GitHub. The technical list under
`###` headings stays here.

## [Unreleased]

- **Play the Network mode again, with two players**, in Clazziquai Edition and in Black Square, on PC and on Android.
  It works on your local network, or over the internet through the project's public server or one that you or a friend run.
- **Private rooms:** online, a room can be kept off the list and joined with its code.
- **See your rival play:** a tall panel with a small lane, the keys held, the last judgment and the live score.
- **Every song is open in the Network**, and nothing of that is saved. The game's original rules apply.
- Before you go online, the game shows a notice about your IP address. Online, only the server sees it. How to play, who
  can play together and what has not been tested yet are in [docs/network.md](docs/network.md).
- **One options screen:** the game's OPTION now holds every option, the game's and the recomp's. It replaces the menu
  that SELECT opened; SELECT on the title takes you there. Data Install, Save Data, Reset Data and the custom control
  setup of the original screen are no longer reachable.
- **Keysounds "With the music"** (Audio): every note sounds on time whatever you press, for those who hear their own
  keysounds late. "From the buttons" stays the default.
- **Bring your save from a PSP or PPSSPP** (Linux and Windows): "Import a PSP/PPSSPP save" on the launcher's first
  screen. The save you had is kept in `save-backups`. A PSP save copied by hand no longer gives a black screen: the game
  keeps it aside as `SD.BIN.psp` and starts anew.
- Auto Velocity starts as Respect on a new install (one that saved "Original" keeps it). The speed slider no longer draws
  numbers on top of each other, and on Black Square it looks like the game's own.
- With an audio offset set, the song's automatic sounds stay in time with the music, and Black Square keeps the offset
  when the opening is skipped.

### Network: game

- On by default on PC and on Android; no socket is opened before the player enters Network, and `EMOTIONALSENSE_METRO_NET`
  takes `menu` (the default), `lan`, `local` or `off` (it replaces `EMOTIONALSENSE_METRO_NET_ID`). UDP 47300-47309 on the
  local network (`docs/diagnostics.md`).
- Black Square (KR) too: two Black Square players, never with Clazziquai. Its play options (wrong key, green notes) stay
  off there, and rooms with different Install Data do not meet.
- Players only meet with the same notes (Link Charts and Season 2) and the same version, and a box says what differs. A
  Clazziquai room where only the Link Charts differ stays open, without the extra difficulties while the two are paired.
- Every song is listed in the room whatever the player level; no save carries the temporary unlock.
- Both players play by the disc's rules for Fever, score and judgment. The Respect speed system (steps of 0.1) does work,
  in the room and during the song, each side with its own.
- The rival's panel is tall and on the right on both machines, the score follows in real time, and the small lane shows
  the notes, the keys held, the last judgment, the combo and the notes missed or let go. A combo bonus goes only to who
  got there first.
- The network resends what is lost, so a bad connection no longer leaves two different results.
- A Network tab in the launcher, in the game's options and in the Android app: player name, own server, rival lane and
  response time (the last two also in RecompLauncher). A profile name of 11 letters can now be challenged.
- A notice about the IP address before going online for the first time to each destination.
- Online takes an own server (`EMOTIONALSENSE_METRO_SERVER`) or a server list (`EMOTIONALSENSE_METRO_SERVERS`): it uses
  the one that answers first, shows the rooms of linked servers and can enter a room on another one, even one that cannot
  be reached from outside. The built-in list has the project's server.
- With a server list the game only sends to the addresses of the list (up to 32 servers).
- Every packet and room notice is checked before the game reads it. A rival's icon, name, key mode or chart that the game
  cannot show is refused; a flood from a server, a forged "another version", a lost or refused message and a made-up song
  time no longer stall, end or disturb a room or the score.
- The Network screens show your controller's buttons instead of the PSP symbols.
- Autoplay does nothing in the Network. Leaving the app on Android during a match ends it and says so.
- Android: the touch buttons are more transparent in Network, and a multicast lock is held while the game is on screen.
- The network files are built with stack protection and fortified libc calls.

### Network: server

- Our own server (`server/`, with a Docker image and `compose.yml`): sessions, rooms, private codes, relay, a port
  opened on the home router (PCP, NAT-PMP, UPnP), hole punching, counts, `status` and OpenTelemetry metrics. No image is
  published.
- Linked servers (a mesh) share public rooms. Only approved keys are accepted (the list's, or `METRO_TRUST`);
  `METRO_BLOCK` and per-address limits keep others out; the key is kept in a volume.
- `metro-server check <host:port> <key>` tests a new server from outside before it goes on a list (`server/MESH.md`). It
  catches an outdated, broken or misconfigured server, not one set up in bad faith.

### Documentation and development

- `docs/network.md` and `SECURITY.md`, with what to do if a server's key leaks.
- Fuzzers for the network readers and the server, and the CI's Actions pinned by commit.

### Added
- `--import-save PATH --edition` and the PLAY row (`metro_saveimport.py`); `pspdecrypt --savedata`
  (`packaging/pspdecrypt-savedata.patch`, cipher code from PPSSPP, GPL-2.0-or-later), applied by every build of
  pspdecrypt and attached to releases.

### Fixed
- LOAD sets an encrypted PSP save (the game's buffer + 16 bytes) aside instead of loading it as data.

## [0.3.0] - 2026-12-31

- **Play the Network mode again, with two players**, in Clazziquai Edition and in Black Square, on PC and on Android.
  It works on your local network, or over the internet through the project's public server or one that you or a friend run.
- **Private rooms:** online, a room can be kept off the list and joined with its code.
- **See your rival play:** a tall panel with a small lane, the keys held, the last judgment and the live score.
- **Every song is open in the Network**, and nothing of that is saved. The game's original rules apply.
- Before you go online, the game shows a notice about your IP address. Online, only the server sees it. How to play, who
  can play together and what has not been tested yet are in [docs/network.md](docs/network.md).
- **One options screen:** the game's OPTION now holds every option, the game's and the recomp's. It replaces the menu
  that SELECT opened; SELECT on the title takes you there. Data Install, Save Data, Reset Data and the custom control
  setup of the original screen are no longer reachable.
- **Keysounds "With the music"** (Audio): every note sounds on time whatever you press, for those who hear their own
  keysounds late. "From the buttons" stays the default.
- **Bring your save from a PSP or PPSSPP** (Linux and Windows): "Import a PSP/PPSSPP save" on the launcher's first
  screen. The save you had is kept in `save-backups`. A PSP save copied by hand no longer gives a black screen: the game
  keeps it aside as `SD.BIN.psp` and starts anew.
- Auto Velocity starts as Respect on a new install (one that saved "Original" keeps it). The speed slider no longer draws
  numbers on top of each other, and on Black Square it looks like the game's own.
- With an audio offset set, the song's automatic sounds stay in time with the music, and Black Square keeps the offset
  when the opening is skipped.

### Network: game

- On by default on PC and on Android; no socket is opened before the player enters Network, and `EMOTIONALSENSE_METRO_NET`
  takes `menu` (the default), `lan`, `local` or `off` (it replaces `EMOTIONALSENSE_METRO_NET_ID`). UDP 47300-47309 on the
  local network (`docs/diagnostics.md`).
- Black Square (KR) too: two Black Square players, never with Clazziquai. Its play options (wrong key, green notes) stay
  off there, and rooms with different Install Data do not meet.
- Players only meet with the same notes (Link Charts and Season 2) and the same version, and a box says what differs. A
  Clazziquai room where only the Link Charts differ stays open, without the extra difficulties while the two are paired.
- Every song is listed in the room whatever the player level; no save carries the temporary unlock.
- Both players play by the disc's rules for Fever, score and judgment. The Respect speed system (steps of 0.1) does work,
  in the room and during the song, each side with its own.
- The rival's panel is tall and on the right on both machines, the score follows in real time, and the small lane shows
  the notes, the keys held, the last judgment, the combo and the notes missed or let go. A combo bonus goes only to who
  got there first.
- The network resends what is lost, so a bad connection no longer leaves two different results.
- A Network tab in the launcher, in the game's options and in the Android app: player name, own server, rival lane and
  response time (the last two also in RecompLauncher). A profile name of 11 letters can now be challenged.
- A notice about the IP address before going online for the first time to each destination.
- Online takes an own server (`EMOTIONALSENSE_METRO_SERVER`) or a server list (`EMOTIONALSENSE_METRO_SERVERS`): it uses
  the one that answers first, shows the rooms of linked servers and can enter a room on another one, even one that cannot
  be reached from outside. The built-in list has the project's server.
- With a server list the game only sends to the addresses of the list (up to 32 servers).
- Every packet and room notice is checked before the game reads it. A rival's icon, name, key mode or chart that the game
  cannot show is refused; a flood from a server, a forged "another version", a lost or refused message and a made-up song
  time no longer stall, end or disturb a room or the score.
- The Network screens show your controller's buttons instead of the PSP symbols.
- Autoplay does nothing in the Network. Leaving the app on Android during a match ends it and says so.
- Android: the touch buttons are more transparent in Network, and a multicast lock is held while the game is on screen.
- The network files are built with stack protection and fortified libc calls.

### Network: server

- Our own server (`server/`, with a Docker image and `compose.yml`): sessions, rooms, private codes, relay, a port
  opened on the home router (PCP, NAT-PMP, UPnP), hole punching, counts, `status` and OpenTelemetry metrics. No image is
  published.
- Linked servers (a mesh) share public rooms. Only approved keys are accepted (the list's, or `METRO_TRUST`);
  `METRO_BLOCK` and per-address limits keep others out; the key is kept in a volume.
- `metro-server check <host:port> <key>` tests a new server from outside before it goes on a list (`server/MESH.md`). It
  catches an outdated, broken or misconfigured server, not one set up in bad faith.

### Documentation and development

- `docs/network.md` and `SECURITY.md`, with what to do if a server's key leaks.
- Fuzzers for the network readers and the server, and the CI's Actions pinned by commit.

### Added
- `--import-save PATH --edition` and the PLAY row (`metro_saveimport.py`); `pspdecrypt --savedata`
  (`packaging/pspdecrypt-savedata.patch`, cipher code from PPSSPP, GPL-2.0-or-later), applied by every build of
  pspdecrypt and attached to releases.

### Fixed
- LOAD sets an encrypted PSP save (the game's buffer + 16 bytes) aside instead of loading it as data.

## [0.2.0] - 2026-12-26

- **The in-game options speak your language** (English, Portuguese, Spanish, Japanese, Korean), with the quit box, the
  update check and the title screen hints.
- **Smoother buttons in the launcher:** the circles, arrows and rounded boxes no longer have jagged edges.
- **If a song starts with the notes out of time,** send `logs/sync.log` from the game's data folder: it records, for each song, how far the sound was from the notes.
- **Retrying a song keeps your Auto Velocity.** After "Retry" in the pause menu the song came back at the game's own speed until the speed was touched again.
- **The calibration speaks your language** (English, Portuguese, Spanish, Japanese, Korean: the launcher's choice, or the system's) and shows the keys and buttons as pictures.
- **The keyboard no longer locks you out of the menus.** Menus always use the arrows, Enter, Esc, Shift, Tab, Ctrl and Backspace, shown on screen; the keys you set are only for the songs, and the number pad can be set too. Because of this, keyboard keys changed before this version go back to the default once (also those set in RecompLauncher).
- **Sharper background videos.** The videos are now upscaled with AMD FSR 1.0 and sharpening instead of just stretched
  (Vulkan, internal resolution 2x or more). "Video upscaling" in the options turns it off.
- **High frame rate now works on Windows.** The game keeps its full speed on fast screens, and "Auto" turns the smoother
  notes on by itself when your graphics driver allows it.
- **Exact note position, always.** Each note is drawn exactly where the song has it, so long notes and speed changes no
  longer shake, and short notes and bar lines come in from the very top of the lane. It works whenever the high frame rate
  is on.
- **Variable refresh (VRR) screens get the smoother notes too**, without changing any option.
- **The game comes back to the last one you played.** Change discs inside the game and it opens there next time.
- **The game opens right away.** Once your game is prepared, opening the program goes straight to it. Quitting from the
  title screen closes everything, and L on the title screen takes you to the launcher.
- **Black Square: a key for the stick notes.** Hold Shift and the PSP's analog stick spins by itself; when a note asks for
  a direction, the game picks the right one. You can change the key in the Keyboard list.
- **Android: choose where the on-screen buttons sit.** Options, Controls, "Button position" sets their height and how far
  they are from the sides of the screen, always the same on both. The buttons move as you drag the sliders.
- **Smoother notes on 60 Hz phones.** What PCs already had on a 60 Hz screen now works on Android too.
- **The AI texture pack command covers all your games.** With both games prepared, building the pack by command makes
  one for each; before, only the default game got it.
- **Choose your controller buttons, and set keys and buttons in RecompLauncher.** The game's options and the launcher have
  a Controller list next to the Keyboard one, and RecompLauncher shows both. A change made in one place shows in the others
  and holds in both games.
- **Updating turns the smoother notes on.** If High frame rate was off, the first run of
  this version sets it back to the default. You can turn it off again in the options; it then stays off.

### Added

- Controller map (`padmap`, `pad_*` in `launcher.json`): the options dialog, the launcher and `recomplauncher.json`, which
  also gets the keyboard list (`key_*`). The menus' button symbols follow it.

- Exact note position is not an option; `--exact-notes off` / `EMOTIONALSENSE_METRO_EXACT_NOTES=off` for diagnosis.
- Keyboard action `stick_spin` (Left Shift; as a Shift it takes both): the stick turns one direction per read while held, and in Black Square
  the judge gets the direction each stick note asks for, from its best window on (`spin_direction`, `game/bsplay.c`).
- Android: `touch_height` (0 to 25 %) and `touch_side` (-8 to 16 %, both sides alike), with a live preview (`TouchPositionActivity`).
- Windows: the Sticky, Toggle and Filter Keys shortcuts are off while the game has the focus.

- Title screen: "Press [L] to go to launcher" (exit code 75), when a launcher started the game.

### Changed

- The program without arguments (PC) and the Android app start the prepared game; exit code 0 closes the launcher too, except
  after a calibration run or when there is a new crash or renderer report. `--run` is unchanged.
- Windows: high fps presents a frame only when the screen has shown the one before (`EMOTIONALSENSE_PRESENT_AHEAD`), and
  `auto` is on again, also on 60 Hz screens, when the driver has `present_wait`.
- Android: high fps also runs on a fixed 60 Hz screen (`psp_render_high_fps_60`), and `auto` turns it on there.
- `--build-texpack` and `--process-texqueue` without `--edition` run for every prepared game; with it, only for that one.

### Fixed

- The AI pack's `play_4b` route played the 2B mode (Clazziquai Edition): it now picks 4B, so a new pack has the 4B art from the start.

## [0.1.0] - 2026-12-24

- **A new way to play two DJMAX Portable classics on PC and Android.** Clazziquai Edition and Black Square
  (Korea) are recompiled from your own disc into a native game. Nothing from the game is downloaded: you
  choose your disc, the launcher builds the game for your computer or phone, and from then on you play
  without an emulator.
- **Both editions, one library.** Play Clazziquai Edition and Black Square, use the Link Disc charts and the
  shared save, and switch between them from the title screen on both PC and Android.
- **The launcher follows your system.** It speaks English, Portuguese, Spanish, Japanese and Korean, has a
  light look in the spirit of Clazziquai Edition and a dark look in the spirit of Black Square, and ships
  with the new official app icon across Windows, Linux and Android.
- **The rules you expect from a modern DJMAX.** Respect Auto Velocity, Auto Fever and the million-point score
  are optional; the original PSP rules are one click away. Unlock all songs and items, choose the button
  symbols, adjust the audio buffer and run at high frame rates on fast screens (not on Windows yet).
- **Built-in audio and video calibration.** Measure sound and display timing inside the game itself, verify
  everything on a built-in playable test pattern, and tune it whenever you switch screens or headphones
  (with a one-time prompt after preparing the game).
- **Your save stays yours.** The launcher keeps the PSP save in one place, backs it up, and never uploads
  anything. Crash reports are written locally and only sent when you choose to open an issue.
- **Android: native Compose launcher and adaptive touch controls.** Choose your disc with the system file
  picker, prepare it on the device, switch editions in one tap, and play with adaptive curved-fan touch
  controls (including a floating analog stick and gentle haptic feedback), a refreshed classic pad, or a
  physical gamepad (which automatically hides the on-screen overlay).
- **Updates for the AppImage.** The AppImage carries its update information; tools such as AppImageUpdate
  can install the next release without downloading it by hand.
- **Link Disc mode works.** With both games prepared, the Black Square plays the Clazziquai songs as on the PSP, with no
  disc to swap. On Linux, Steam Deck and Windows, the Link Disc entry of either title menu goes straight to it.
  On Android it is reached from the Black Square menu; the Clazziquai entry says so.
- **The game tells you about new versions** (copies downloaded from GitHub). A dialog on the title screen offers the
  update, and **Check for updates** in the in-game options asks right away. The launcher downloads it, checks it and
  recompiles the game; no need to choose your disc again (on Android, press Prepare and Install once after updating). The daily check can be turned off in the launcher; under
  RecompLauncher or Quiver it never runs.
- **The song's title card stays for 2 seconds** before the gameplay, however fast the song loads.
- **Clazziquai Edition: menus no longer race after a failed song or on the pause screen.** Black Square gets Auto Fever
  back and plays the full Son of Sun by default.
- **Safer preparation, on PC and Android.** The launcher first checks that your disc image is identical to the
  original disc, and only then writes anything. A bad dump is refused and your install stays as it was.
- **New option: judgment windows**, in the launcher and in the in-game options. *Respect* (default) uses DJMAX Respect V's windows
  (fan-measured), the same milliseconds in every song; *Portable 3* makes MAX 100% easier to hit; *Original* is the
  disc's own timing. Club Tour always uses the original.
- **Button symbols on the Clazziquai Edition's Club Tour** (PC): its map and popups now show your controller's buttons
  instead of the PlayStation ones.
- **Black Square's mode select shows your controller's buttons** (PC) for EXIT and OK, like the rest of the game.
- **Notes scroll more smoothly on 60 Hz screens** (Linux and Steam Deck). "Auto" frame rate now does this by itself; choose "Fixed" for the
  original 60 fps. "Unlimited" goes up to the
  screen's refresh rate.
- **The gear is now upscaled by AI** instead of looking soft, with the gentler avideo4 model even when your pack uses
  DAT2. A texture pack made before this is rebuilt the next time you build it.
- **The gear keeps its shape with the AI texture pack**: its see-through corners no longer show as a grey rectangle.
- **One texture pack build now covers every game you added**, and the upscaling between songs serves them all.
- **Keyboard keys can be changed on the computer**, in the launcher (Options, Controls) and in the game's own options.
  The same keys apply to both games.
- **On Windows the two games now switch inside the same window, as on Linux.** Press the switch button on the title
  screen to go from Clazziquai to Black Square and back (when both discs and both saves exist); Link Disc,
  "Restart the game" and "Open the launcher" work the same way. The game is prepared once per disc as before; the
  first start after updating rebuilds a game made by an earlier version, without asking for the disc again.
- **On Windows the game stays at 60 frames for now.** "Auto" keeps the original rate there; "Unlimited" and the
  numbered limits can slow the game to half speed on some screens, so leave the option on "Auto". This is a known
  issue.
- **On a Steam Deck, lower the screen's refresh rate to sixty hertz.** At the higher rate the falling notes
  shake; this is a known issue.
- **On Windows the game now closes when you quit it.** The crash-report logger could wait forever for itself on the
  way out, leaving the game running in the background with no window.
- **Your data now lives beside the program.** The first start moves it from the old user folder; if the same
  save is in both places, the one beside the program stays and the other is kept in `save-backup/`. This also
  stops RecompLauncher installs from asking for the game twice.
- **When "Update" fails, the launcher now opens and says why** instead of the game just closing.
- **The launcher's window fits small Windows screens with display scaling on.**
- **On a fresh Windows, the update check and the texture downloads no longer fail** on the site's certificate.
- **Preparing your second game no longer changes which one starts first.**
- **Do not delete the program's folder when you update by hand:** your saves are inside it now.
- **If your saves cannot be moved there, the launcher now stops and says why** instead of starting without them.
- **HD textures turn on by themselves** when there is a pack, including one you made, and the launcher offers to
  build it right after preparing the game.
- **The launcher works with a controller alone.** On a Steam Deck or another handheld it has its own file browser
  for choosing the disc, and a DualSense (or any pad) now works in it on Windows. "Add another disc" goes away
  once both games are there.
- **The speed slider no longer shows through** the screen fade, the song's title card or a dialog over the pause screen
  (Respect speed).
- **New textures are upscaled between songs with DAT2 too**, not only with avideo4.
- **Each AI texture model keeps its own pack**, so you can switch between avideo4 and DAT2 and compare them. Picking a model
  with no pack, in the launcher or in the game, offers to build it when you return to the launcher.
- **Internal resolution is automatic by default** (it follows the screen, up to 4x; at most 2x on Android). If you had 1x
  saved from before, it becomes automatic once.
- **One "Frame rate limit" option**, automatic by the screen's refresh rate.
- **HD textures can be built on the Steam Deck** (and from the AppImage in general): the upscaler crashed there.
- **The loading screen no longer freezes** while the game is rebuilt after an update.
- **A VRR option** (G-Sync / FreeSync) in the launcher, the in-game menu and RecompLauncher. On Windows, turn it
  on by hand.
- **× / A now confirms and ○ / B cancels** by default (on a Nintendo controller, A confirms and B cancels), and the
  button symbols start as Xbox's, changing to PlayStation's for a PS3, PS4 or PS5 pad. The option can still keep ○.
- **In RecompLauncher, Clazziquai Edition and Black Square are now two games**, each with its own tile, disc and play
  time. If you already play there, your saves, settings and prepared games stay as they are, and the update needs no
  disc. The "Edition to play" option is gone: the tile you press is the game that starts. If you had prepared only one
  of the two, pressing the other may open this program's own window, which asks for that disc.

### Added

- Linux x86-64 launcher as an AppImage (with `gh-releases-zsync` update information and the `.zsync` file; release candidates keep `-rcN` in the version and also follow newer
  candidates)
  and as a `.tar.gz`; Windows x86-64 launcher as a `.zip`; Android arm64 and x86_64 APKs.
- Build kit per PC target (zig on Linux, llvm-mingw on Windows): the compiler, SDL2, LGPL FFmpeg, libchdr,
  `pspdecrypt` (GPL-3.0, separate process), `allegrexrecomp`, the runtime and game sources, and the
  per-edition host objects. The kit builds the game from the player's own disc on the player's machine.
- Portable build kit manifests (`scripts/make_manifest.py`, `scripts/make_kit.py`), the kit compiler
  (`launcher/metro_kit.py`), launcher packaging (`scripts/build_launcher.py`), release helper
  (`scripts/release.sh`) and the legal/name guard (`scripts/release_guard.py`).
- `recomplauncher.json` at the top of each package and at the AppImage root, for RecompLauncher and Quiver
  Launcher: inputs, prepare/start commands, the `done` marker (`<data>/metro_prepared.json`), saves, config,
  and the Metro options as settings.
- The launcher opens its window instead of failing when a frontend starts it without a disc or before the
  game is prepared.
- `--progress-lines` for window-less preparation by a frontend and `--selftest` for the kit.
- CI (`linux`, `mingw`) and a release workflow that builds the source tarball, the Linux and Windows
  packages (and the Android APK), guards every artefact and drafts the release.
- `LICENSE` (MIT), `CHANGELOG.md`, `THIRD_PARTY_NOTICES.md` and the third-party licence texts under
  `licenses/`.
- In-engine audio and video calibration (`game/calibrate.c`, `game/calib_song.c`, and opt-in `psp_audio_host_*`
  helpers in `psprecomp`): infinite audio click loop until 16 valid taps, native video calibration stage,
  playable 4B test chart with holds, synced A/V offsets, empty-save boot handling (`metro_skip_opening`), and
  Black Square `analog_intro=skip` guard during calibration.
- One-time post-prepare / post-texture-pack calibration prompt (`calib_prompted`) across PC and Android in all
  5 locales.
- Official project icon (`launcher/assets/icon.png`, `game/app_icon.h`, Android adaptive icon + mipmaps) across
  Windows, Linux/AppImage, and Android.
- Android adaptive touch controls (`TouchControlsOverlay.kt`): curved-fan C3-A layouts (2B/4B/5B/6B/4BFX/6BFX)
  plus refreshed classic pad, CE white/gold and BS black/ruby themes, blue/red/cyan lane highlights, floating
  drag-anywhere analog stick with fast fade-out, screen-aware menu buttons, configurable haptic feedback with
  multi-tier fallback, and automatic hiding when a physical or built-in gamepad is detected.
- Android partial-install alert when tapping **Install module** with only one of two discs prepared.

### Security

- The disc image (ISO, CSO/ZSO, CHD) is checked by size and SHA-256 before anything is written, on PC and Android.
  Installs made before this check keep working; they are checked the next time an image is read.
- Disc images with unsafe file names are refused.
- The program now connects to GitHub to look for new versions (once a day, can be turned off; Android gains the
  Internet permission for it). Downloads are checked against the release's `SHA256SUMS`.
- Extracting another image replaces the whole `disc/` folder (saves in `ms/` are not touched); the module and the
  settings file are written atomically.
- Android: the launcher's internal requests (install result, game restart) no longer accept other apps.

### Changed

- `recomplauncher.json` lists the two editions as `games` (`clazziquai`, `blacksquare`), each with its own input; the saves stay one
  shared list. New `--disc EDITION=IMAGE` for `--prepare`. `--prepare --progress-lines` without an image rebuilds every edition from its
  extracted disc after an update, where it used to open the window. The manifest no longer offers a folder as the disc (never read).
- Windows plays through the shell (`shell/main.c`): each edition is `metro_game_<edition>.dll` (it exports only `metro_game_run`), loaded
  with `LoadLibraryEx` and freed with `FreeLibrary`; the shell is `emotionalsense-metro-shell.exe`. The Windows kit builds the DLL and the shell
  (`shared`, `lib_format`, `shared_ldflags` in `target.json`), `release_guard.py` refuses `metro_game_*.dll`, and `check_win_syntax.py` also
  checks the game as a library and the shell. A thread of the shell makes and pumps the window on Windows: made by the main thread, the
  game's window thread deadlocked in `SDL_SetWindowTitle` (a Win32 window answers cross-thread calls only from its owner thread). Run
  under Wine (null and Vulkan renderers), not yet on a real Windows.
- `es_crash_shutdown` on Windows (exception filter, SIGABRT handler and abort behaviour put back, watchdog ended); the stdout/stderr tee is
  not started inside the shell on Windows.
- `tex_pack` is `auto` by default (`on`, `off` as before); RecompLauncher shows it and can build the pack while
  preparing.
- New `vrr` setting and `--vrr` / `EMOTIONALSENSE_METRO_VRR`.
- Default data folder: `$RECOMPLAUNCHER_DATA`, else `recompdata/` or `EmotionalSense-Metro-data/` beside the
  program (`launcher/metro_migrate.py` moves the old one).

- The launcher builds with the kit compiler instead of requiring CMake, a C compiler and `-dev` packages on
  the player's machine. A source checkout without a kit still falls back to the system toolchain.
- Windows packaging and the Windows pipeline are supported (`pspdecrypt.exe`, `.exe` tools, DLLs beside the
  game).
- Documentation: new README with the download table, requirements, first use, controls, options, data
  location and common problems; `docs/launcher.md`, `docs/diagnostics.md` and the Android documentation
  updated.
- New launcher defaults: the million-point score on both editions, Auto Fever on Clazziquai Edition only,
  and on Black Square autocorrect off (`key_match` `strict`) and green notes off (`green_notes` `normal`);
  speed stays `original`. Explicit choices already saved, including `original`, are kept. The Black Square
  never enables Auto Fever (the native path is unreliable): the option is hidden in the launcher, on Android
  and in the in-game options dialog, and the host ignores it whatever the source.
- Android launcher migrated to a native **Jetpack Compose** UI (`MetroComposeUi.kt`) with Android 16 edge-to-edge
  support (`enableEdgeToEdge` + predictive back), sun/moon theme toggle icons keeping the light (Clazziquai)
  and dark (Black Square) themes across portrait and landscape layouts, a 1-tap **Clazziquai | Black Square**
  switcher (main screen and Options), and top-center title-screen buttons for in-game options and seamless
  fade-to-black disc swapping.
- Android: the header button cycles the theme through Auto, Light and Dark (PR #18).

- Black Square: Auto Fever (`Respect`) is back: the Fever fires by itself when the gauge is full and the lane keeps your speed. The Fever
  itself comes from the effector picked on song select (Triangle): with OFF there is no Fever, x7 is still charged by hand. With the AUTO x5
  effector, Respect lets the game's own auto fire and gives it the button's gauge sizes (the game's auto asks for more).
- Black Square: the full-length Son of Sun is always in the Arcade and Freestyle lists (the video-end pacing fix of R50 resolved
  its broken combo and score); it is no longer an option.
- Black Square: Respect Fever now also starts by itself with the x7 effector.
- RecompLauncher manifest: judgment, audio and video offset and the 24/60 ms audio buffers.

### Fixed

- The launcher no longer stalls at 71% during recompilation: a silent child process blocked the output read,
  freezing the progress bar and the cancel button. Output is drained on its own thread and the recomp step
  reports real milestones.
- Keysounds (notes) in both editions are no longer cancelled out on mono phone speakers: Pentavision's pan
  formula passes a negative left volume (`-4032` / `-2539`) to `__sceSasSetVolume`, which inverted the left
  channel's phase by 180° and cancelled ~98.5% when downmixed to mono; `hle_SasSetVolume` now keeps the
  magnitude without phase inversion.
- Android: choosing "Restart the game" from the in-game options dialog no longer aborts with
  `reset requires all guest threads to have ended` (restarts are relayed via `LauncherActivity` after the
  `:game` process exits).
- Calibration: with a texture pack on, its screens were not drawn (the overlay registry held 4 clients, the calibration was the 5th).
- Calibration: a tap later than 250 ms changed sign (280 ms read as -220 ms); the tap window now covers the whole audio offset range.
- Calibration: cancelling while a stage was still loading opened it anyway; the 4B test average no longer adds up earlier runs;
  "Finish early" keeps the taps already made; "Reset offsets" goes to the result screen to be saved; a failed save is logged.
- CE: GAME OVER and the pause menu (where the SOUND EQUALIZER setting jumped by several values per press) are paced again: the pad read
  waits for the vblank sample, as on the PSP (`METRO_CTRL_READ_BLOCKS`, as the Black Square since R50).
- Android: the install confirmation shows up when you return to the launcher, and Cancel ends a pending install;
  "Calibrate" works with the game still open in the background; "Prepare" after a preparation is about the edition on
  screen, not the last image picked.
