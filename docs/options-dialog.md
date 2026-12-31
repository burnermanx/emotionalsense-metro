# Noto Sans for `sceLibFont`, and the host's dialogs (CE-KR)

Round 23. Two things that share one text engine (`game/mfont.c`): the text the game asks of `sceLibFont`, and the dialogs the
host draws on the title screen ("Quit the game?" and the options of the recomp). Nothing of the game's art or of the PSP's own
font (PGF) is used or read: the shapes are distance functions and the glyphs come from Noto Sans.

## Fonts
`third_party/noto/` (SIL OFL 1.1, both licences and the URL and sha256 of every original in `SOURCE.txt`): Noto Sans Regular and
Bold (Latin, Greek, Cyrillic), Noto Sans CJK KR Regular (Hangul) and Noto Sans CJK JP Regular (kana, CJK punctuation, fullwidth
forms and the 2965 kanji of JIS X 0208 level 1). They are **subsets** made by `scripts/subset_noto.sh` (`pyftsubset`, glyphs
dropped, nothing redrawn, no hinting, no layout tables: `stb_truetype` reads neither) from the unmodified downloads; the
downloads stay out of the repository. A code point goes to the first face that has it (Latin, Hangul, Japanese).

| File | Size | Covers |
|---|---|---|
| `NotoSans-Regular-sub.ttf` | 68.9 KB | U+0020..024F, Greek, Cyrillic, general punctuation, arrows, a few symbols |
| `NotoSans-Bold-sub.ttf` | 68.9 KB | the same, bold (dialog titles and answers) |
| `NotoSansCJKkr-Regular-sub.otf` | 1.49 MB | Hangul syllables (all 11172) and jamo |
| `NotoSansCJKjp-Regular-sub.otf` | 0.70 MB | kana, CJK punctuation, fullwidth forms, 2965 kanji |

Total 2.33 MB, embedded at configure time (`game/CMakeLists.txt`, the same way as Lato): the Linux release binary went from
18,338,976 to 20,696,528 bytes (+2.36 MB). The Japanese face is the JP one (not the KR one, which would draw the kanji with Korean
shapes). **Kanji outside JIS level 1 and all of Han in Korean text are not shipped:** a code point no face has is blank, half an
em wide, and the trace counts it (see below).

## `sceLibFont`
`game/hle_djmax.c`. `GetCharInfo` returns real, proportional metrics and `GetCharGlyphImage` rasterises the glyph with
`stb_truetype`, anti-aliased, into the format the game asks for (4 bit, 4 bit reversed, 8, 24, 32 bit; the game only uses 4 bit:
`fmt=0`), taking the maximum with what is already in the buffer (neighbouring glyphs may overlap by a pixel).
The game never sets a size or a style (no `sceFontSetResolution`/`SetFontStyle` call is imported, and the battery counts no
`(unimplemented)`), so there is one size: **14 px em, Bold** (`METRO_FONT_EM`), cell 16 rows, baseline 13 (user request after the first version, 12 px Regular: it looked smaller and thinner than the old 8x8 font, capital 8.6 px against 9 and words too loose). Capital height 10.0 px against 9 of the 8x8 font, x-height 7.6 against 6; word space / mean letter advance (the game's space step taken as 8 px) 1.05 against 1.12 for the 8x8 (9/8) and 1.32 for 12 px Regular. Only the Latin face has a Bold weight in the subsets: Hangul, kana and kanji stay Regular (a Bold CJK pair would add about 2.2 MB). Things measured while doing it, none
of which the old bitmap font could show:
- `(x0, y0)` in the glyph request is the top left of the **bitmap**: the game has already added `bitmapLeft` and taken `bitmapTop` off
  its own baseline (it is `maxGlyphAscender + 2 - bitmapTop` in y). The old stub drew from there too.
- The game steps its pen by **`sfp26Width` + 1 pixel** (accumulated in fractions, floor at the use); it never reads `advanceH`
  (+40) in `SceFontCharInfo`, nor any of the `GetFontInfo` fields (each was set to 30 in turn: x did not move). So `width` is written as
  `advance - 1`. The space is not asked of the font at all: the game puts a fixed 7 to 9 pixels there, wider than Noto's
  natural 3.5 px, so words are loosely spaced (as they were with the 8x8 font).
- The struct was also wrong in the old stub: `advanceH` is at +40, not +48. Fixed to the real order (`width, height, ascender,
  descender, bearingHX, bearingHY, advanceH, bearingVX, bearingVY, advanceV`).
- Coverage goes through a gamma of 0.75, otherwise 4-bit thin strokes wash out on the game's light boxes.

## What the game asks for
`EMOTIONALSENSE_METRO_TRACE_FONT=1` logs every distinct code point asked for, "no face has it" for the ones the subset lacks, and a
summary by range at exit (`font: N distinct code points asked for, M missing`).

Measured on copies of the data, software renderer (the null renderer draws no text at all), 0 missing in every case:

| Language, screen | Distinct code points | Ranges |
|---|---|---|
| Korean, Club Tour first-run messages (scene 16) | 60 | ASCII 9, Hangul 51 |
| Korean, "return to title screen?" (Select Music) | 12 | Hangul 11, `?` |
| English, "return to title screen?" | 15 | ASCII 15 |
| Japanese, "return to title screen?" | 11 | kana 9, kanji 1 (U+623B), fullwidth `?` 1 |

The Japanese case is why the JP face exists: with Hangul and kana only, U+623B was the one missing code point. The other routes
(`menus`, `season2`, `arcade_2b_play`, `season2_smoke`, `play_2b`) draw no `sceLibFont` text at all. **Not measured:** the Japanese
Club Tour messages and any other message box a route did not reach (the Japanese profile was made from a Korean one through the
game's own Option > LANGUAGE; on a fresh profile the choice was not saved by my script), so kanji beyond JIS level 1 there would show
up blank and in the trace. The text that goes through `sceLibFont` is only the game's *message boxes*; song titles, menus, scores
and the "OK/Cancel" bars are the game's own textures.

## The dialogs (`game/dialog.c`)
Look measured on the game's own question box (the user's capture): panel 449 x 141 units, `#EEEEEE`, radius 6, a gold border
about 1.5 units wide (dark at the top left, bright at the bottom right) that blends into the grey; answers on bars of 97 x 25
units, `#990000`, whose ends fade out over 23 units, the chosen text white and the other black. All sizes are units of the
480 x 272 frame times the overlay's scale, so `--internal-scale` sharpens them. The text is Noto Sans at run time (`mfont_draw`):
no pre-generated masks.

- **Quit the game?** Cancel (the game's own, so cross, or circle with `--confirm cross`) or **Esc** on the **title proper** opens it, **No**
  selected. Left/Right/Up/Down pick, confirm acts, cancel or Esc close. **Yes** ends the game cleanly: the host leaves its main
  loop and exits with code 0, and the launcher that started it (PC window, Android) closes too: no window comes back. It does come
  back after a crash or an error (any other code), a new crash or renderer report, or a run started only to calibrate.
- **L on the title proper** opens the launcher (code **75**, as the row "Open the launcher" below), only when a launcher started the
  game. The press must start on the title; not on the game's own OPTION screen. The game never sees L there.
- **The title proper** is told by the scene machine: scene `METRO_SCENE_TITLE` whose object has vtable `0x00137124` and
  byte `+0xB7` = 1 (`game/editions/ce_kr.h`). After START the same scene draws the mode list (byte 0): cancel there goes back to the
  title by itself and is left alone. (Measured by dumping the object every 10 vblanks across title, carousel and mode list; the only
  other word that changes is the carousel's index.) 20 steady reads are needed before a press counts.
- **Options screen:** START or confirm on **OPTION** in the title carousel (entry `METRO_TITLE_ITEM_LINK - 3`) reaches the game,
  which opens its own OPTION screen, and ours is drawn over it, on black, from the first frame the game could show it. The
  Android options button turns the carousel to OPTION first and does the same. It is a drawing of ours in the colours of each
  edition (no art of the game). Three columns: category, option, values. The third column is empty while the cursor is on the
  categories. Up/Down wrap; Right or confirm goes in and chooses; cancel (or Left, in the middle and right columns) goes back one
  level; cancel or Esc on the categories, or confirm on **Exit**, closes. Up to 8 rows show, with scroll.
- **Under our screen** (`cover_filter` in `game/dialog.c`): the game gets no button. When ours closes (and no box or list of ours
  is left) the game gets cancel until its OPTION closes, and the screen stays black until 8 game frames after that: the game
  still presents OPTION for 6 (Black Square) or 7 (Clazziquai) frames after it has left it. It leaves with its own return to
  the title. "OPTION is up" is told by the word `METRO_OPTION_MARK` of the title object (`game/editions/*.h`), which differs from
  its title value while OPTION is open; an edition without that address opens our screen in place of the game's, as before.
  The game's bytes changed on our screen reach RAM only after that: on leaving, the game's OPTION saves its whole block to
  `SD.BIN` if a byte differs from what it had on entry, and with `unlock_all` the block in RAM holds the unlock. So only the bytes
  the player changed are written, by us (`game/sdbin.c`).
  Calibration leaves OPTION first. If OPTION does not open, or does not close (the log says which), the buttons go back to
  the game, uncovered.
- **SELECT on the title** takes the carousel to OPTION with the game's own Left and Right (any button of the player's stops it). The title's corner says "Press [SELECT] for options".
  The first time, a box says the options are there now; the marker is the file `options_note_seen` beside `launcher.json` (not a
  key in it: the launcher drops the keys it does not know).

  | Category | Rows (key in `launcher.json`, or the byte of the game's option block) | Live |
  |---|---|---|
  | Game screen | Gear position (+1), Combo display (+2), Fever style (+3) | yes |
  | Game | `speed`, `fever`, `score`, `judgment`, `unlock_all`; Black Square: `key_match`, `green_notes`; Difficulty (+7) | `unlock_all`: restart |
  | Controls | `buttons`, `confirm`, `keymap`, `padmap` (not on Android), Control type (+6; CUSTOM only if the save has it) | lists and +6: yes; others: restart |
  | Video | `high_fps`, video upscaling, VRR, `tex_pack`, texture model, `tex_filter` | mostly restart |
  | Audio | `keysounds`, `audio_buf`, calibration, Sound output (+5) | `keysounds`: next song; buffer: restart |
  | Network | `net_name`, `net_server`, `rival_lane`, `net_rtt` | yes |
  | General | Language (+8), Auto save (+0xB), check updates, restart, open launcher | language: restart |

  A recomp option is written at once to `<data>/launcher.json` (`es_json_set`, flat JSON, temp file + rename) and applied if it is
  **live**. The values shown are what the game started with (the host seeds them), then `launcher.json`, then the launcher's default.
- **The game's own options** (`game/sdbin.c`): the block is `METRO_OPT_BYTES` in RAM (CE `0x19F4A0`, BS `0x1AC074`) and the same
  bytes at `METRO_SD_AT` of `SD.BIN` (CE 9216 of 12080, BS 9396 of 12900). A change goes to RAM at once (the gear moves in the next
  song). On close only the changed bytes are written, in place, and only if the file still has the expected size and the bytes read
  at opening; otherwise nothing is written and the log says so. Without an `SD.BIN` the change stays in RAM. Values, the same in
  both editions: gear 0 left, 1 centre, 2 right; combo 0 in, 1 out; fever style 0 new, 1 classic; sound 0 speaker, 1 earphone;
  control 0 A, 1 B, 2 custom; difficulty 0 easy, 1 normal, 2 hard; language 0 Korean, 1 English, 2 Japanese; auto save 0 off, 1 on.
  **Auto save off** (CE) is written to `SD.BIN`, but the game turns it on again at its next boot.
- **No longer reachable** (they lived on the game's OPTION screen): Data Install, Save Data, Reset Data and the CUSTOM control
  configuration.
- On the typing screens of the Network, Up/Down change the cell, Left/Right move, OK saves, Back leaves as it was; a keyboard types
  directly (`;` is `:`). A value that is not valid shows a sentence and is not written.

  Inside the Network (scenes 13 and 14) every song is open in both the CE and the BS, whatever `unlock_all` says (`game/unlock_net.h`): only in memory, locked again on leaving and around every save, so no save carries it (log `unlock: network open=N` / `restored=N`). Records set in a match stay.

  Not in the screen: `audio_offset` (a number, the launcher keeps it as one and the host reads it from the command line), a
  custom texture pack path, the renderer and window options (launcher only).
- **Closing with changes that need a restart (2026-12-14):** if a restart-only option differs from what the game started with and
  something can restart it (the shell, or a launcher that waits), closing the screen asks "Restart to apply the changes?" with
  RESTART and CANCEL (the default). RESTART restarts as the row below does; CANCEL writes the old values back to launcher.json and
  closes; back on the box returns to the options. Routes: `scripts/check_shell_restart.sh ce:b bs:b ce:undo bs:undo`.
- **Restart the game / Open the launcher** are rows of General, only when a launcher started the game (`EMOTIONALSENSE_LAUNCHER_BACK=1`,
  which `metro_config.build_run_env` sets). Restart asks "Restart the game?" (Yes/No) and exits with code **76**; the launcher
  starts it again with `launcher.json` read afresh, so every option applies. Open the launcher exits with **75**: the GTK launcher
  shows its window again (and takes the options from `launcher.json`, otherwise its next Play would save the old ones over them);
  the command line launcher ends. Any other code is passed on.
  **In the shell** (one window, `docs/shell.md`) Restart does not exit: the screen fades out, the game returns `METRO_RUN_RESTART` (14) and the
  shell runs the same edition again in the same process and window. The launcher's old command line and `EMOTIONALSENSE_METRO_*`
  values for the options of this dialog are dropped for the restarted game (the dialog's `launcher.json` is the truth), and both
  editions read and write the launcher's root `launcher.json` (`--config <root>`, the host's `cfgdir`), not the edition folder's.
  Outside the shell (`--nowindow`, tools and routes; an old plain executable) nothing changes: code 76 for the launcher.
- **On the title**, bottom left: the version and the update notice and, when a launcher started the game, "Press [L] to go to
  launcher" (L1, LB or L); top left in the Black Square. Drawn dark with a white halo: the game's title is a light picture.
- **Language:** the launcher's five (English, Portuguese, Spanish, Japanese, Korean): the launcher's choice, else the system's,
  as the calibration picks it. The texts are in `game/dialog_text.h`, keyed by the English string; `scripts/test_calib_text.py`
  checks fields, glyphs and that the dialog's lists all have a row.
- **Off switch:** `EMOTIONALSENSE_METRO_EXIT_DIALOG=0` (no dialog, no hint, the filter passes the pad through).

## The one overlay
`psprecomp` takes one overlay function. `game/overlay.c` (`metro_overlay_add(draw, gen)`) registers once and calls its clients in
order: the tribute (`game/tribute.c`) and the dialogs today, with room for four (the Round 24 upscaler notice is the third). A
client's `gen` is 0 while it has nothing to draw and otherwise changes with its picture; the dispatcher reports 0 when every client
is idle and a hash of the numbers otherwise, so the window keeps its layer while nothing changes. A client without `gen` makes the
whole answer 0 (the window then calls the overlay every frame).

No apresentador Vulkan direto (`psprecomp/src/vk_present_impl.h`), o passe de overlay é limitado por scissor à caixa dos
pixels com alfa do layer (margem de 2 px) — os pixels transparentes não contribuem no blend premultiplicado. No PC a
imagem saiu idêntica com e sem o scissor (`EMOTIONALSENSE_VK_PRESENT_SHOT`); `EMOTIONALSENSE_OVERLAY_FULL=1` restaura a
caixa inteira para A/B ou rollback.

## Tests
- `scripts/routes/exit_dialog.script`: title, cancel opens, cancel closes, opens again, Left, confirm: exit code 0.
- `scripts/routes/title_launcher.script` (with `EMOTIONALSENSE_LAUNCHER_BACK=1`, CE and BS): L on the title exits with 75.
- `scripts/routes/options_dialog.script` (CE and BS): SELECT to OPTION and the note, open, one option in four categories, close,
  SELECT again (no note), quit; `check_scripts.sh` requires the values in `launcher.json` and that only the gear byte of `SD.BIN`
  changed.
- `tests/test_sdbin.c`: what is written to `SD.BIN`, and when nothing is.
- `scripts/routes/net_options.script` (CE and BS): types a name and a server in the Network category with the pad, changes the
  other two rows; requires the four values in `launcher.json` and the refused server not written.
- `scripts/routes/options_restart.script` (with `EMOTIONALSENSE_LAUNCHER_BACK=1`): "Restart the game" exits with 76.
- `scripts/check_shell_restart.sh` (`scripts/routes/shell_restart.script`, CE and BS, a small real Vulkan window for about 20 s): through the shell,
  changes Button symbols, Texture filter and Audio buffer, restarts, and requires one process, one window, run 1 with code 14, run 2 with the
  new values in its `options:` line and the root `launcher.json` updated.
- `EMOTIONALSENSE_SHOT_OVERLAY=1` makes the captures carry the overlay.
- Launcher: `launcher/tests/test_config_cli.py` (`TestRunGame`).

## Black Square (Round 33)
The game's own OPTION screen used to run inside the title scene with nothing to tell it from the carousel; it no longer opens
(START and confirm on OPTION are ours). Route `bs_option_cancel`: into our screen and back out level by level (no quit box), then
off OPTION and cancel (one box).

The title scene object of the BS has the same device (vtable `0x00143B1C`, byte `+0xEF`, in `bs_kr.h` since Round 30), so `METRO_HAS_DIALOG` is on and the box needs nothing else. Route `bs_exit_dialog` (quit box: cancel opens it, CIRCLE closes it, YES exits with code 0) and `bs_options_dialog` (the options screen) are the CE routes run on the BS data. The `buttons` row is still shown in the BS box although `buttons` is compiled out there (Round 34); it saves its value and has no effect.

## Keyboard: menu keys and song keys
- Menus have fixed keys, whatever the map says (`psp_window_set_menu_keys`): arrows = d-pad, Enter = confirm, Esc = back, Left/Right Shift = L/R,
  Tab = triangle, Ctrl = square, Backspace = SELECT. Enter is START too, except in the pause (START resumes).
- In a song the configured map applies and Esc is START (pause). The key list names what each key does in a song.
- In a calibration Space taps, Enter finishes and Esc cancels.
- The Enter of Alt+Enter (full screen) is never a button.
- With the keyboard as the last thing used, "Button symbols: Automatic" shows ENT, ESC, TAB, CTL, Backspace and the Shift arrows.
- Test aid: `EMOTIONALSENSE_TEST_KEYS="600:Return,700:Escape"` (vblank:SDL key name, held 6 vblanks).
