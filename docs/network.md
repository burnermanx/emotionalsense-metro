# Network

The game's own Network mode, for two players, on the local network or over the internet.

**There is no public server yet.** On the local network you need no server. Online, someone has to run one
([server/README.md](../server/README.md)). The Network is in the source and not yet in a release: 0.2.0 does not
have it.

It is on by default, on PC and on Android. No socket is opened before you enter Network in the game's menu, and
they are closed when you leave.

## Who can play together

Two players on:

- **the same game**: Clazziquai Edition with Clazziquai Edition, Black Square with Black Square;
- **the same version** of EmotionalSense-Metro;
- **the same notes**: Link Disc charts and Season 2 on Clazziquai Edition, Install Data on Black Square.

A room with other notes or another version is not listed, and the game says what differs. A room of the other
game is not listed either, without a message. One exception, on Clazziquai Edition: if only the Link Disc charts
differ, the two can play, and the side that has them does without the extra difficulties while they are paired.

## Local network

1. Both players open **Network** in the game's menu and choose **Local network**.
2. One makes a room and the other joins it, on the game's own screens.

IPv4 only, on the same subnet. A firewall has to let **UDP 47300 to 47309** in from the local network. If none
of those ports is free, the game goes back to the title without a message.

## Online, with your own server

1. Start a server, or get the address of a friend's: [server/README.md](../server/README.md).
2. Both players set **Own server** to the same address (`<IPv4>:<port>`, in the Network tab of the options).
3. Both open **Network** and choose **Online**.

Before the first connection to a server, the game shows a notice about your IP address. Nothing is sent before
you choose **OK**. The notice says that your opponent will see your IP address: online that is not so, see
[Who sees your IP address](#who-sees-your-ip-address).

### Private rooms and codes

Online, the player who makes a room is asked **Who can join this room?**

- **Public: anyone** lists the room for everyone on the server with the same game.
- **Private: only with the code** does not list it. The room shows a code. The other player chooses **Enter a
  code** and types it, with a keyboard or a controller.

A code has 10 letters and numbers, or 6 if the server is not part of a mesh. It is for one room: a new room has a
new code.

## Options

In the launcher (**Options**, **Network** tab) and in the game's own options (SELECT on the title screen).
RecompLauncher shows only **Rival lane** and **Response time**.

| Option | Values | What it does |
|---|---|---|
| Player name | up to 10 letters, numbers, spaces, `-`, `_`, `.` | the name your opponent sees; empty: your profile's name |
| Own server | `<IPv4>:<port>` | a server of your own, used instead of the server list; empty: the list |
| Rival lane | On, Original | On: during a match, the rival's tall panel with a small lane. Original: the screen of the disc, and your side stops sending its live score and lane news |
| Response time | Off, On | the time to your opponent in milliseconds, in a corner of the screen; during a song it keeps the last value of the room |

## Inside the Network

- Every song is open in the room, whatever your level. None of that is saved.
- Fever, score and judgment follow the disc's original rules on both sides. The **Respect** speed system does
  work, and each player chooses their own ([respect-options.md](respect-options.md)).
- There is no autoplay.

## Who sees your IP address

| How you play | Who sees it |
|---|---|
| Local network | your opponent, and whoever else is on that network |
| Online | whoever runs the server, or servers, your game connects to. **Not your opponent**: a server never passes it on to a player |

## Known limits

- There is no public server, and the official server list is empty.
- **Nothing is encrypted.** Whoever is on the path, the server's owner included, can read and change a match. Play
  on a network and on a server you trust.
- The game's notice before going online says that your opponent will see your IP address. Online they do not.
- A match ends after 15 seconds of silence from the other side. Leaving the app on Android ends it too.
- The pause buttons do not pause a Network song, as on the PSP.
- The rival's lane is partly guessed until news arrives; after a long network failure a note may stay as guessed.
- In tests with 200 ms of delay each way, the host's copy of the rival's small lane differed from the rival's own.
  Whether it shows on screen was not checked.
- Black Square: **wrong-key judgement**, **green notes** and the analog intro option do nothing in a match, and the
  Network screens still show the PSP's button symbols.

## What has not been tested

- A real carrier-grade NAT (CGNAT) on 4G or 5G.
- The server on ZimaOS and Umbrel.
- The server's `arm64` image running.
- Windows and Android on real devices: the tests used Wine and an emulator.
- Two real machines over Wi-Fi with the current version: the last such test was a PC and a Steam Deck, on
  2026-12-26, with an older build.
- UPnP and a change of the home IP address: only simulated.
- The notice on screen after a connection drops in the middle of a song: proven only in part.

## Read more

| For | Document |
|---|---|
| Environment variables, log lines, protocol between games | [diagnostics.md](diagnostics.md#network-mode) |
| The launcher's Network tab (in Portuguese) | [launcher.md](launcher.md) |
| Android (in Portuguese) | [android.md](android.md#network) |
| Running a server | [server/README.md](../server/README.md) |
| Linked servers and the server list | [server/MESH.md](../server/MESH.md) |
| The server's protocol | [server/PROTOCOL.md](../server/PROTOCOL.md) |
| Reporting a security problem, a leaked server key | [SECURITY.md](../SECURITY.md) |
