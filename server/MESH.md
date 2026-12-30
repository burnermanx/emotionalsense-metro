# The server mesh

Servers find each other and share their **public** rooms: a player connected to any of them sees all the
rooms, and a private code says which server its room is on. A match stays on one server; the player
talks to it directly. The protocol is in [PROTOCOL.md](PROTOCOL.md), "Between servers".

## METRO_MESH
| Value | Effect |
|---|---|
| empty | the list is `server/servers.json` of the project's `main` branch on GitHub |
| `https://...` | another list |
| `off` | not in a mesh: 6-character codes, nothing is sent that a player did not ask for |
| anything else | a local file; if it cannot be read at start, the server does not start |

`http://` is refused. A list from the network is read every 30 minutes (after a failure, 1 minute,
doubling up to 30); the last good copy is kept, and until there is one the copy built into the program.

The game does not read the project's list yet: its address is not filled in, so approving a server there does not
bring it players.

## Mesh version
A number of the mesh's behaviour, `1` today. It is not the version of the player protocol (MTRS) nor of the game.
It shows in the start log (`mesh version 1`), in `status` (`mesh_version`) and in `check`. A neighbour more than 2
away is refused; a server that is the old one of the two writes `mesh: this server is too old for a neighbour
(version 1, the neighbour has 4): update it`, once.

**When it goes up:** by 1, in a release where the mesh's behaviour changed from the previous release. It is what
the server says of itself, so it catches an old server, not a liar.

## servers.json
```json
{"format": 1, "servers": [{"host": "metro.example.org", "port": 47310, "key": "<64 hex>"}], "blocked": ["203.0.113.7", "198.51.100.0/24"]}
```
At most 32 servers, 1024 blocked addresses and 64 KiB; names in lowercase, ports from 1024. `key` is the server's
public key (`metro-server key`) and is required: a missing or repeated key, or two with the same 4-character code
prefix, refuses the whole file, as any other wrong item does. `host` is required too: a home server needs a name
that follows its IP (dynamic DNS). A blocked address is cut at once. A server only needs to know one other: it
learns the rest from it.

## Who may join
A server takes a neighbour only if its key is **approved**: in the list it uses, or in its own `METRO_TRUST`
(that server only: a game with the project's list does not show the rooms of a neighbour that is not on it). A key
taken out of the list loses its place at the next read. An unapproved server still works alone, for whoever sets
it as their own server. A neighbour whose mesh version differs by more than 2 is refused too.

**Private mesh:** a local file with `"private": true` and the keys; the same rule, and private and loopback
addresses are allowed. `"private"` is ignored in a list from the network.

## Getting on the project's list
1. Start the server, run `metro-server key` and open a pull request with its address and key.
2. The maintainer runs the entry test from another internet connection. It prints its own key first; put that key
   in the server's `METRO_TRUST`, restart, and leave it there while the test runs:

       metro-server check metro.example.org:47310 <the server's key>

3. Only a `passed` run (every line `ok`, exit 0) is merged. `not checked` does not pass. Take the key out of
   `METRO_TRUST` afterwards.

**The test catches a server that is out of date, broken or badly set up, not bad faith:** its owner can change the
program afterwards. Against that there are `blocked`, taking the key out of the list, and `METRO_BLOCK`. The test
runs once, at the entry; nothing tests a server again. It says nothing about reachability by other players.

**Who the game talks to:** only the IPs of the list's names (not the ports: a server behind CGNAT changes them). An
address that a server gives the game for any other IP is ignored. So a server has to be in the list to receive players.
The game does not check a server's key: it has no signature code, and trusts the list and the address. A server of the
player's own (`EMOTIONALSENSE_METRO_SERVER`) is followed to its neighbours, internal and blocked addresses still refused.

## Ports
Neighbours are answered at the address their packets come from, so **the outgoing port must be the
listening one**. With Docker, use the machine's network, as `compose.yml` does, or publish the same
port on both sides (`-p 47310:47310/udp`) and forward it by hand.

The server asks the home router to open its port, and two of its neighbours check it: one asks another
to send a KNOCK to the address it sees ([PROTOCOL.md](PROTOCOL.md)). A server found **closed** says so
to its neighbours, which leave it out of their server lists; its rooms stay in theirs. A player gets in
by hole punching, asked for through the player's own server. Where that fails, the room moves to that
server, if it is one of `servers.json`. With no third server to check, the port is `unknown` and the
server behaves as before.

## Risks
- The owner of a server sees the IP of whoever connects to it, and can read and alter the matches on it.
  Only approved keys join, and the game only goes to the list's addresses, but approval is trust in the owner.
- The key is the server's identity: whoever copies the `key` file can pose as that server. What to do: [SECURITY.md](../SECURITY.md).
- The version a server says is its own word.
- A server can copy another's rooms and advertise them as its own.
- Whoever has many IPs can take the 48 places not kept for the list's entries.
- With much packet loss another server's rooms may leave the list for some seconds and come back.
- A closed room may stay up to 10 s in the other servers' lists, and a server that stopped up to 30 s in
  their server lists.
