# Diagnostics: crash and Vulkan reports

What the player can share when something goes wrong. Nothing is sent automatically.

## What the game writes

- **Crash or freeze:** `<data>/crashes/crash-<UTC date>-<time>.txt` (`<data>` is the edition's data folder: the data
  folder for Clazziquai Edition, `<data>/editions/bs_kr` for Black Square). Written by `game/crash.c` on a fatal signal
  (`kind: segv|abort|...`) or when the display stops for 20 s (`kind: hang`; `EMOTIONALSENSE_METRO_HANG_SECONDS`).
  The header has `kind`, `detail`, `time`, `edition`, `disc`, `version`, `psprecomp`, `target`, `os`, `renderer`, `gpu`
  and `options` (only the game's own `EMOTIONALSENSE_METRO_*` options, never other environment variables), followed by
  the guest registers and call stack, the last firmware calls and the last log lines. No save, no disc content, and the
  home folder is printed as `~`. `EMOTIONALSENSE_METRO_CRASH=0` turns it off.
- **Vulkan did not start:** `<data>/logs/renderer.log` (`game/host.c`), written on every start with `result:` equal to
  `vulkan`, `software-fallback` or `failed`.
- Tests: `EMOTIONALSENSE_METRO_CRASH_TEST=segv|abort|guest|hang` makes the game fail after 120 vblanks.

## What the launcher does

After each run the launcher compares `<data>/crashes` with the list from before the run (`metro_launcher.crash_reports`)
and reads `logs/renderer.log` (`renderer_report`, only if newer than the start of the run and not `vulkan`). For each new
crash report, and for a Vulkan that did not start, it shows a plain operating-system dialog (`report_dialog`), not a screen
of the launcher: `MessageBoxW` on Windows (Yes/No), `zenity`, else `kdialog`, else `tkinter.messagebox` on Linux. The text
says where the report is, that nothing is sent automatically, and gives `https://github.com/burnermanx/emotionalsense-metro/issues`.
Two choices: **Open folder** (opens the report's folder in the file manager) and **Close**.

- A freeze report from a run that then ended normally (exit 0) shows no dialog. If a crash and a Vulkan report both
  exist, the crash comes first, then the Vulkan one.
- The player attaches the report to the issue; `launcher/metro_launcher.py` also builds a pre-filled `issue_url` and
  `renderer_issue_url` (form `crash.yml`) for tools that want it, but no button opens it.
- The PC GUI only; the CLI (`--run`) prints nothing extra. On Android the launcher shares the `perf.log` and
  `renderer.log` files through the system share sheet (`LogShareProvider`); the crash-report dialog above is not
  in the Android app yet.

`.github/ISSUE_TEMPLATE/crash.yml` is the form the link points to. Tests: `launcher/tests/test_crash_report.py`.

## sync.log

`<data>/logs/sync.log`, always written, truncated at each run: for every song, at 1, 2, 4... 32 s (and 2 s after a pause), how long the note clock ran against what each audio channel played (`behind`, ms), the silence the channel got because it ran dry, and what was queued. Compare a good start with a bad one.

## Network mode

`game/net_adhoc.c` and `game/net_link.c` stand in for the PSP's ad hoc libraries over UDP, so two machines on the same
local network (or two instances on one computer) can play the Network mode of the Clazziquai Edition or of Black Square
(KR), each only with itself. On by default on the
PC: nothing opens a socket before the player enters Network, and the sockets are closed on leaving. On by default on Android too (`docs/android.md`, "Network").

- `EMOTIONALSENSE_METRO_NET=lan` uses the private network the computer is on (IPv4); `=local` only 127.0.0.0/8, for
  two instances on one computer (each needs its own data folder). `=off` keeps the single-player
  stubs, in which choosing Network in the game's menu leads nowhere (for tests that must not open a socket).
- `launcher.json` also has `net_name`, `net_server`, `rival_lane`, `net_rtt` and `net_ip_ok` (the first four also in the Network tab of the options).
  `EMOTIONALSENSE_METRO_SERVER`, `_SERVERS` and `_RIVAL` win over it; it is read again when the network window opens.
- `EMOTIONALSENSE_METRO_NET=menu` (the same as unset on the PC) shows a window when the game opens its network dialog: **Local network** (the same as
  `lan`) or **Online**, through our server (`server/`). The server's address comes from
  `EMOTIONALSENSE_METRO_SERVER=<IPv4>:<port>` or from a server list (next item); there is no public server, so without
  either Online only says that none is configured. Neither player sends anything to the other's address. Without linked
  servers both must reach the same one; with servers in a mesh (`server/MESH.md`) each may be on a different one. A
  room is public (everyone on the server, or on the servers linked to it, with the same edition and version sees it) or private: the owner sees its code
  in the lobby, and only who picks **Enter with code** in the window and types it (6 or 10 letters; controller or
  keyboard) sees the room. Without the code it is not listed. The code is for one room: if the owner leaves the lobby
  and creates another, there is a new one.
- Before the first **Online** or **Enter a code** to a destination, the window says that the server (or servers) and the
  opponent will see the player's IP address. Nothing is sent before **OK** (log `net: IP notice`, then
  `net: IP notice accepted`), which writes `net_ip_ok` in `launcher.json`: `list`, or the own server's address. Another
  destination asks again; the local network never asks. A test that goes online unattended writes `net_ip_ok` first.
- With `net_rtt=on`, a paired player sees `NN ms` (`999+ ms` above that, `-- ms` without a measure in the last 20 s) in
  the room and in the song: top right, bottom left in Black Square. It is timed with the computer's clock between the
  game's own clock request (channel 0, command 2) and its answer (command 3), so nothing new is sent, and it includes up
  to one frame of waiting on each side. The game asks about every 7 s and only in the room; during the song the last
  value stays. With `EMOTIONALSENSE_METRO_TRACE_NET` each one logs `net: response time <n> ms`.
- `EMOTIONALSENSE_METRO_SERVERS=<https URL or file path>` gives the list of servers instead of the (still empty) built-in
  address. The format is that of `server/servers.json`; a file is for tests, and only it is used. A downloaded list is
  kept in `servers.json` in the data folder and used when the download fails. With a list and no server of your own,
  nothing is sent to an IP the list does not have, not even to a server that another one names. The session goes to the
  server of the list that answers first. To enter a room of a server nobody can reach from outside, the guest asks,
  after 2 s of silence, for the room to be moved to the server they are on; the room's code changes.
  `EMOTIONALSENSE_METRO_SERVER` still wins over the list.
- A local server for tests: `cd server && go build -o metro-server . && METRO_MESH=off METRO_ROUTER=off
  METRO_LISTEN=:47310 ./metro-server` (`./metro-server status`, with the same variables, prints the counts). With `off`
  in both it talks to no router and to no other server.
- Log lines of the window: `net: open (menu), ...`, `net: window, scene <n>, vblank <n>`, `net: local network`,
  `net: online`, `net: window cancelled`, `net: no session with the server (<state>)`, `net: the server is gone
  (<state>)`, `net: the server is full`, `net: room refused: <why>`, `net: private room`, `net: room code <code>`,
  `net: online, room found by its code`, `net: server list not loaded from its source: <why>`, `net: saved server list
  ignored: not a server list`, `net: server list from <download|saved|package|file|nowhere>, <n> servers`, `net: <k> of
  <n> servers usable`, `net: server <i> of <n> answered first in <ms> ms` (with `EMOTIONALSENSE_METRO_TRACE_NET`, also
  `net: server list: <host>:<port>` and `net: server at <address>`), `net: no room by this code (<n>)` (`MTRS_FIND` in `game/net_mtrs.h`: 3 no
  such room, 4 busy, 5 too many wrong codes, 6 another game, 7 on another server); the states are those of
  `game/net_mtrs.h`.
- In the Network, Fever, score and judgment follow the disc's rules on both ends, whatever the Respect options say; the
  Respect speed system does work, each side with its own (`docs/respect-options.md`).
- Sockets exist only while the game is in Network and are closed when it leaves. Each session draws a new random
  address. The local network uses no outside server and no typed IP; Online goes through a server (above). No IPv6.
- **Ports:** UDP 47300 (room notices, shared by the instances) and the first free one of 47301 to 47309. A firewall
  has to let UDP 47300-47309 in from the local network. With none free, the game goes back from Network to the title
  without a message (the log says `net: no usable network or no free UDP port`).
- **Delivery (protocol 2, `game/net_rel.c`, `tests/test_net_rel.c`):** UDP loses, repeats and reorders, and the game
  sends most of its messages once. Every game packet carries a number. What the game repeats by itself (channel 0,
  messages `01`, `0D` to `11`) is not confirmed, and only a late or repeated one is dropped. Everything else is kept
  until the rival confirms it and is taken only in order (one that comes early is dropped and sent again, with no
  reordering queue). It is confirmed only once it is in the game's queue. Resending: after 100 ms, doubling up to 1 s,
  the 8 oldest at a time; back to 100 ms when a confirmation advances. With 64 waiting the match ends as a timeout.
  The pace is fixed, not measured from the round trip: to be revisited for play over the internet.
  In a match, the score (`0F`) and combo (`10`) of the moment are also sent every vblank, as two copies of the game's
  own messages, not confirmed (the game sends each only about three times a second). They start with the game's first
  `0F` and stop one second after its last; from a `13`, `14` or `15` (GAME OVER, winner, end) until the next `0D` or
  `0E`, none is sent and a `0F` or `10` that arrives late is discarded, so the result cannot change. The combo is drawn
  in the rival's lane (below).
- **Combo bonus:** in a match each bonus goes to one player, the one whose combo reached the goal earlier in the song
  (an exact tie goes to the room's owner). The game would give it to itself at once, so `game/net_fair.c` holds it: at a
  goal each side sends message `1A` (channel, `1A 00`, player, goal 0 to 10, song time as u32 little-endian;
  `FFFFFFFF`: "I did not get there first"), confirmed and resent like the game's own guaranteed ones. A side that has
  not reached the goal answers once its song is past the other's time, or after 1 s of waiting. With both answers both
  sides pick the same winner, and only the winner's game is shown the goal's combo: it gives the bonus as usual and sends
  its `12`. `1A` never reaches the game. A goal still without both answers when the winner message (`14`) goes out is
  given to nobody. Everything starts over at each song (`0C`). The wait for a bonus is at most about the round trip of
  the network plus how far apart the two songs are.
- **Joining and leaving:** the guest repeats its request every 0.5 s for up to 60 s, the owner answers a repeat from
  its member with the same acceptance, and a cancel or goodbye goes out three times.
- **The challenge has a time limit (the game's own):** the owner is asked whether to accept, and a guest left unanswered
  for about 8 to 10 s shows "No response from competitor." and ignores a later yes. Meanwhile it logs
  `refused: packet, type 06: song list cursor out of range`: its song list is only built once it is accepted, and the
  owner sends `06` again. A scripted host has to keep answering until the guest arrives; fixed frame numbers miss a slow one.
- **Limits:** datagrams from outside the computer's own subnets are dropped; 16 rooms or join requests, 2 per IP
  address; a rival sending more than 3000 packets a second ends the match (a match peaks near 150; a game stopped for almost
  15 s reads all that was waiting at once), as does 15 s of silence; at most 20
  `net: refused: ...` lines per run.
- **Pairing secret:** every packet of a match carries 8 random bytes agreed when it was joined. It stops a machine that
  does not see the match's traffic from interfering. It does **not** protect from one that does (a sniffer on the same
  network can copy it, end the match or take a free room), and nothing is encrypted. Use it on a network you trust.
- **Packets:** another protocol version or edition, unknown kinds and wrong sizes are dropped
  (`tests/test_net_link.c`). The protocol is version 5; it does not talk to older ones. The first 7 bytes of the header
  never change, so a room notice of another version is still recognised and reported. Every packet the game reads is checked first (`game/net_msg.c`, `tests/test_net_msg.c`):
  channel, then messages with a fixed size per type, sent by the right side, with the player byte, the sender's
  address and every field the game uses as an index, a count or a string in range. The room notice is checked too.
  CE-KR and BS-KR only (their edition byte is 1 and 2): an edition without the table leaves the network off. Black
  Square has five key modes in Network (values 1 to 5), Clazziquai four (1 to 4). Still unchecked: info byte 41 of messages 04/05 (a
  pointer table index of unknown size) and byte 11 of the room notice (its reader was not found).
- **Same notes on both sides:** the room notice carries one byte with what changes the charts (Link Charts, Season 2;
  on Black Square, its Install Data instead of Season 2) and `NET_RULE_ALL_SONGS`: the room lists every song whatever the
  player level (the game hides the songs whose NM level is above a limit set by it; the level shown and saved does not
  change; log `net: song list level=L songs=N mode=M`), so a build without the rule is told "another version".
- **Mixed room (CE only):** a difference in Link Charts alone does not refuse the room. The guest's byte of rules also goes
  in the join request. While the two are paired, the side that has the charts (Black Square prepared and `link_charts` on)
  closes the added columns (level 0, which the game's column key skips) and reads the corrected charts from the CE disc
  again; if the owner is on a closed column it goes back to NM as a key press would, and both sides show why. Everything
  returns when the pair ends. Log: `link charts: rival without the Link Disc: N of M charts closed, K swapped for the disc's`,
  `link charts: Link Disc back: ...`, `net: song S column C closed, back to NM`.
  A room that differs, or one of another protocol version, is not listed or joined: a box in the game says what differs
  (once per search) and the log has `net: room refused: ...`. Unlocked songs, saves and file contents are not compared.
- **Autoplay** (`EMOTIONALSENSE_METRO_AUTOPLAY=1`) does nothing while the Network is open (`autoplay: off in the
  Network`).
- **Leaving the app (Android):** leaving while in a room or a match ends it (the rival gets a goodbye) and the player is
  told on return (`net: left the app, match ended`). SDL holds the game's thread while the app is in the background, so
  the goodbye may only go out on return; until then the rival waits for the 15 s of silence (not measured on a device).
  Pause buttons do not pause a Network song, as on the PSP.
- `keysounds: with the music` in the log: this song runs with `--keysounds music` (`EMOTIONALSENSE_METRO_KEYSOUNDS`);
  `av_offset: N note sounds moved M ms`: an audio offset moved the song's note events (`docs/timing-ce.md` §5).
- `EMOTIONALSENSE_METRO_TRACE_NET=1` logs `net: t=<ms> <what> peer=<last byte of the address> len=<n> <hex>` for every
  packet and matching event (`send` and `recv` once per message, not per resend; `live` for the per-vblank score and combo and for the lane's `1B`). When the sockets close, a line says
  how many messages were sent again and how many discarded on arrival. The logs hold the game's packets: keep them out of the repository and out of reports.
- **Testing a bad network (Linux, no root):** inside `unshare -Urn`, join two network namespaces with a `veth` pair, run
  one instance with `=lan` in each, and on both ends add, for example,
  `tc qdisc add dev <veth> root netem delay 50ms 10ms loss 5% duplicate 5%` (the delay is one way).
- **Black Square:** the three play options (wrong key, green notes, analog intro) do nothing in a Network match
  (`docs/bs-play-options.md`). `scripts/routes/bs_network_menu.script` walks from the title to the Network menu and cancels the
  window; the battery runs it and `net_menu.script` (CE) with the variable unset, inside `unshare -Urn`.
- **The rival's panel (both editions):** in a match it is drawn tall and on the right on both machines, with the
  guest's own values on the left (`game/rival_panel.c`, `tests/test_rival_panel.c`).
  `EMOTIONALSENSE_METRO_RIVAL=original` draws it as the disc does, and also stops this side from sending the score and
  combo every vblank.
- **The rival's lane and combo:** in the tall panel a small lane shows the song's notes falling in time, with the rival's
  combo inside it (`game/rival_lane.c`, `tests/test_rival_lane.c`). The columns the game draws in blue are blue and the stick's note is striped like a rainbow. The notes come from the chart this game loaded (the
  same song and key mode on both sides), never from the network. What the rival does comes in a loose message, `1B`
  (`game/net_lane.c`, `tests/test_net_lane.c`): the keys held, the song time and the last 24 note results, sent when one
  of them changes (at most once a frame) and every 100 ms otherwise. Each side reads them from its own judge, with no new
  hook. The panel lights the keys held (L and R as halves of the strip under them; the analog stick does not light),
  shows the last judgment ("MAX 100%" to "MAX 1%", or "BREAK") for half a second, flashes a column red on a BREAK and
  darkens a long note that was missed or let go. Until the news of a note arrives it is guessed: a tap goes away at the
  line and a long note stays held. Nothing is resent: after a long network failure a note may stay as guessed. When the
  news is late by more than half a beat, the whole lane is drawn that much behind, moving there gradually. The combo is
  the value the game itself received from the rival, hidden at 0, outside the song and after the rival's GAME OVER.
  `EMOTIONALSENSE_METRO_RIVAL=original` turns it all off together with the tall panel, and this side sends no `1B`.
- With `=off`, choosing Network in the game's menu leads nowhere, as before the mode existed.
