# MTRS protocol, version 1

The Network mode's server does matchmaking and relay over UDP (IPv4). It wraps the game's packets and
does not read them: a whole `MTRN` packet travels as the opaque payload of a `DATA` packet. A player
never learns the other player's address. There is no encryption: whoever is on the path (the provider,
the server's owner) can read and change a match; the token only keeps out those who are not on it.

## Running
`METRO_LISTEN` (default `:47310`), `METRO_MAX_ROOMS` (default 100, 1 to 500), `METRO_MAX_KBPS`
(outgoing kilobits/s, default 16000). An invalid value ends the program with a message. SIGINT and
SIGTERM end it with status 0. The log has counts only: never an address, code, token, id or notice.

## Header
24 bytes, integers little endian.

| Offset | Field |
|---|---|
| 0 | `MTRS` |
| 4 | version (1) |
| 5 | type |
| 6 | payload length (u16), equal to the rest of the datagram |
| 8 | key (16): before the session, the client's random **nonce**; then the session's **token** |

The first 6 bytes never change between versions. The client discards anything from the server that
does not carry its nonce or token.

| Type | Name | From | Key | Payload |
|---|---|---|---|---|
| `0x01` | HELLO | client | nonce | 16 zeros (padding) |
| `0x02` | OPEN | client | nonce | cookie 16, edition 1 |
| `0x03` | PING | client | token | empty |
| `0x04` | LIST | client | token | page 1 |
| `0x05` | HOST | client | token | options 1 (bit 0 = private, bit 1 = wanted id; the others zero), with bit 1 the id 8, then notice 1 to 64 |
| `0x06` | ENTER | client | token | 0 + room id 8, or 1 + code of 1 to 12 characters |
| `0x07` | KICK | client (owner) | token | slot u16 |
| `0x08` | LEAVE | client | token | room id 8 |
| `0x09` | SERVERS | client | token | empty |
| `0x0A` | MEET | client | token | address of the room's server 6, ticket 8, room reference (like ENTER: 0 + id 8, or 1 + code) |
| `0x10` | DATA | both | token of the receiver or sender | 1 to 512, opaque |
| `0x81` | CHALLENGE | server | nonce | cookie 16 |
| `0x82` | WELCOME | server | nonce | token 16 |
| `0x83` | VERSION | server | zeros | lowest and highest version accepted, 1 + 1 |
| `0x84` | ROOMS | server | token | page 1, total u16, count 1, then for each room: id 8, IPv4 4, port u16, length 1, notice |
| `0x85` | STATE | server | token | number u16, role 1, reason 1, slot u16, id 8, length 1 + code, length 1 + notice |
| `0x86` | ERROR | server | token (nonce when it answers OPEN) | refused type 1, reason 1 |
| `0x87` | SERVERLIST | server | token | count 1 (0 to 64), then for each server: IPv4 4, port u16 |
| `0x88` | MOVED | server | token | answering ENTER: IPv4 4, port u16; to a room's owner, 14: IPv4 4, port u16, ticket 8 |

Types `0x20` to `0x26` go between servers (and KNOCK from a server to anyone): see "Between servers". An address is the four IPv4 bytes in
reading order and the port, little endian like every integer.

- **Role:** 0 in no room, 1 owner, 2 guest. **Slot:** 0 = no guest; each new guest takes the next number (0 is skipped).
- **Reason of the last change (STATE):** 0 none, 1 you left, 2 the other one left, 3 the other one went silent, 4 removed by the owner.
- **ERROR reason:** 1 already in another room, 2 no such room (also a wrong code), 3 busy, 4 server full, 5 too many from your address, 6 too many wrong codes, 7 another edition.
- The code is only in the owner's STATE, the notice only in the guest's. Role 0 has a zero id, no code and no notice.
- Edition: 1 = CE_KR, 2 = BS_KR.
- A client packet is at most 536 bytes. Only ROOMS (up to 1134) and ANNOUNCE (up to 1130) may be longer.
- **Room address (ROOMS):** all zeros (IP and port) for a room of the server that answers.

## Rules
1. **Proof of address, keeping nothing:** HELLO gets a CHALLENGE of the same size (40 bytes). The cookie is the first 16 bytes of HMAC-SHA256(key drawn at start, IP + port + nonce + 30 s period). The current period and the one before are accepted. Only an OPEN with a right cookie makes the server remember the player.
2. **No reply to an unproven address is larger than the request.** VERSION only answers a HELLO type of another version, and only if the packet has at least 26 bytes. Types `0x81` to `0x86` received by the server are dropped silently, so two servers never answer each other.
3. **A repeated OPEN** (same address and nonce) gets the same WELCOME. With a new nonce, the old session of that address ends and another starts. A late copy of the OPEN of the session just replaced is dropped.
4. **A session is bound to its address.** The right token from another address is dropped silently. A player whose address changes opens another session.
5. **Everything may be repeated.** The server never resends: the client repeats a request until STATE shows what it wants.
   - HOST creates the room; from its owner it only replaces the notice (the private option stays).
   - ENTER of the room you are already in answers STATE.
   - LEAVE only counts for the current id and KICK for the current slot: a late copy does not close the next room or remove the next guest.
   - Accepted PING, HOST, ENTER, KICK and LEAVE answer STATE to the sender. If the change reaches the other player, that one gets STATE too.
   - The STATE number grows with every send of the session; the client ignores older ones (compare as a wrapping u16: newer when `(int16_t)(new - last) > 0`).
6. **LIST** returns only public rooms of the same edition with no guest, 14 per page, with the total: first this server's, oldest first, then the other servers', one from each in turn, so a server with many rooms does not push the rest out. Game version and rules stay in the notice, and the game warns about them.
7. **DATA** swaps the sender's token for the receiver's and forwards the same buffer. With no peer it is dropped. The server never tells an address, not even in ERROR.
8. **Loss:** 15 s without a valid packet ends the session. The owner's room closes; a guest's slot opens again. The other one gets STATE with reason 3.
9. **Ids and tokens** come from the system's random source. **Code:** 6 characters from `23456789ABCDEFGHJKLMNPQRSTUVWXYZ` (30 bits), unique among open rooms. ENTER by id of a private room answers "no such room".
10. **Code in a mesh:** 10 characters, 4 of the server and then the 6 above. The 4 are the first 20 bits of SHA-256 of the server's public key, 5 bits per character of the same alphabet. ENTER with the code of another active server answers **MOVED** with its address and spends only the request limit, not the wrong code one. An unknown start counts as a wrong code; if two servers share a start, the one known first wins. "Already in another room" is checked before all of this. Without a mesh the code has 6 characters.
11. **SERVERS** answers SERVERLIST with the active servers of the mesh that can be reached (none without a mesh).
12. **MEET** asks this server to introduce the player to the server of another room, so that one opens its own network to the player: see "Reaching a closed server". The address must be an active neighbour's (else ERROR reason 2). There is no other reply: the answer is the CHALLENGE from that server.
13. **HOST with a wanted id** (bit 1) makes the room with that id, which must not be zero or in use (ERROR reason 3). ENTER by that id is accepted even if the room is private: the ticket is 64 bits that only two players know.

## Limits
Above a rate limit a packet is dropped without a reply.

| Limit | Value |
|---|---|
| Sessions | 1024 in all, 16 per IP |
| Rooms | `METRO_MAX_ROOMS`, 2 per IP |
| `METRO_BLOCK` | IPs or CIDRs, players and servers, mesh on or off: nothing from them is read |
| Outgoing bandwidth | `METRO_MAX_KBPS`. Above it, on average, **new rooms are refused** (reason 4); matches are not cut |
| HELLO | 10/s per IP (burst 20), 2000/s in all |
| OPEN | 10/s per IP (burst 20), 2000/s in all, counted after the cookie |
| DATA, per session | 240/s (burst 240) and 32 KiB/s of datagram (burst 64 KiB) |
| Other types, per session | 10/s (burst 20); LIST costs 10, SERVERS 5, MEET 2 |
| MEET passed on to another server | 2/s per IP (burst 4) |
| Wrong code | 5 per IP, 1 back every 12 s, and 200/s in all. With none left, every ENTER by code is refused |
| After a KICK | the removed IP cannot return to that room for 10 s (reason 3) |

## Between servers
The mesh only advertises rooms: a match stays on one server and the player talks to it directly. Same UDP
port and format. Everything here expires by itself: no acknowledgement, resending or goodbye. Each server
has one `ed25519` key pair, drawn once and kept in `metro-server/key` in the user's configuration folder.

**Who may join.** A server registers another only if that public key is **approved**: in the server list it
uses, or in its own `METRO_TRUST`. A key that leaves the list loses its place at the next read. An
unapproved server still serves its own players; no approved server shows its rooms or its address.

**Version.** Each side says its mesh version (1) in the handshake. A difference above 2 is refused; the
newer one still answers PEER_OK, so the older one can log that it must be updated.

| Type | Name | Key | Payload |
|---|---|---|---|
| `0x20` | PEER | nonce of who dials | cookie 16, public key 32, version u16, signature 64 |
| `0x21` | PEER_OK | the same nonce | public key 32, address of the dialer as seen here (IPv4 4, port u16), version u16 |
| `0x22` | ANNOUNCE | a handshake nonce | number u32, options 1 (bit 0 = "I was checked and I am closed", the others zero), count 1 (0 to 14), then for each room: id 8, edition 1, length 1 (1 to 64), notice; signature 64 |
| `0x23` | PEERS | a handshake nonce | number u32, count 1 (0 to 64), then for each server: IPv4 4, port u16; signature 64 |
| `0x24` | CHECK | a handshake nonce | number u32, step 1 (0 = ask this one, 1 = knock on this one), IPv4 4, port u16, nonce 16; signature 64 |
| `0x25` | INTRO | a handshake nonce | number u32, player's IPv4 4 and port u16, ticket 8, room reference; signature 64 |
| `0x26` | KNOCK | the nonce of the CHECK, or zeros | empty (24 bytes) |

1. A sends HELLO to B, which answers CHALLENGE. A checks the nonce it drew for **that address** and sends PEER: the dialer has proved its address, and the right nonce proves the other one.
2. B checks the cookie, that A's key is approved, the signature and the version, records A as **not yet active** and answers PEER_OK. A repeated PEER gets the same answer. A checks the key and the version of PEER_OK the same way.
3. Both send ANNOUNCE. A server becomes **active** when a packet with a right signature arrives from it. Only active ones appear in ROOMS, MOVED, SERVERLIST and PEERS, and only those not closed in SERVERLIST and PEERS.
4. **Signature:** `ed25519` over `"MTRS mesh 1"`, the public key of **who receives** and the whole packet up to the signature. With the destination in it, B cannot pass on to C what A signed for B. In PEER, sent before A knows B's key, 32 zeros take its place: it proves A holds the key it names.
5. **Number:** one counter per process, always growing. The receiver keeps the last one of each nonce and drops lower or equal ones; a new nonce counts from zero, so a restarted server is heard at once.
6. **Cheap filter first:** known source, right nonce, the neighbour's rate, new number; only then the signature.
7. **Both dial at once:** each keeps the two nonces (the one it drew and the one it accepted), takes either and sends the latest.
8. PEER from a registered address: same key, only the nonce changes; another approved key: its rooms are erased and it is not active again. One key, one neighbour: the record at its old address goes only when the new one becomes active. A key whose 4-character code prefix is that of another neighbour's key is refused.
9. A server that sees its own key in PEER or PEER_OK has itself in the list: it records nothing and does not dial that address until the list is read again.
10. Types `0x81` to `0x88` received by a server are dropped silently, except the CHALLENGE of a dial in progress.
11. CHECK and INTRO are signed like ANNOUNCE and PEERS, with the same filters and the same counter.
12. **KNOCK is never answered.**

**Reaching a closed server.** The router's answer never decides whether the port is open: a check from
outside does. Server H, once it has an active neighbour S and S's PEERS, picks up to 3 of them (C, with
another IP than S; first the ones it never dialled) and sends S a CHECK step 0 with C's address and a new
nonce, again after 1 s. S, only for two active neighbours with different IPs, sends C a CHECK step 1 with
H's address **as S sees it**. C sends a KNOCK with that nonce to it **from a new port**. A KNOCK during
the check, with the right nonce and from C's IP, means **open**; three silent candidates, **closed**; no
candidate, **unknown**. Until it is decided, at most 10 s, H dials only the list's entries, one every 2 s,
and none once a neighbour is active. The check runs again when H loses every neighbour or most of them see it
at another IP. A closed server
sets bit 0 of its ANNOUNCE; its rooms stay in ROOMS and MOVED.

**Punching.** A player of S sends MEET for a room of H; S sends H an INTRO with the address of the
player's session. H looks the room up (by id only public ones, by code any); if it exists and has no
guest, H sends a KNOCK to the player from its main port, which opens H's network to the player. With a
ticket that is not zero, H also sends the room's owner a MOVED of 14 bytes with S's address, if its own
port is not known to be open and S is an entry of H's list: the owner takes the room to S.

**Rooms.** A server announces its public rooms with no guest (the 64 oldest), 14 per ANNOUNCE, every
3 s (give or take 0.5 s) to each neighbour; with none it sends an empty ANNOUNCE as a sign of life. A
room not repeated for 10 s is gone, a server not heard for 30 s.

**Who to dial.** The entries of the server list, always: with no answer, after 5 s, doubling up to 5 min.
Addresses learned from PEERS only if allowed and not blocked: a new nonce per try, at most 5 tries, and
the record is forgotten 1 h later. A registered server is not dialled; one silent for 30 s goes back to
the queue. PEERS goes right after the neighbour's first valid packet and every 60 s, without the
receiver's own address.

**Allowed address:** internet IPv4 and port from 1024. Refused: private, loopback, link-local,
multicast, `0/8`, `100.64/10`, `192.0.0/24`, `192.0.2/24`, `198.18/15`, `198.51.100/24`,
`203.0.113/24`, `240/4`. It applies to what the mesh teaches, to the source of a PEER and to what DNS
returns. A **local** list file may say `"private": true` (a closed network): private and loopback then
pass too.

| Limit | Value |
|---|---|
| Neighbours | 64, 16 places of them kept for the list's entries; 2 per IP (entries do not count) |
| Rooms per neighbour | 64, the first received |
| Packets from a neighbour | 10/s (burst 20) |
| PEERS accepted | 1 every 30 s per neighbour |
| PEER | 10/s per IP (burst 20, shared with OPEN), 200/s in all |
| HELLO sent | 5/s in all: the most anyone can make a server send to third parties, with the KNOCK below |
| KNOCK sent | 5/s in all (burst 5) |
| INTRO sent | 5/s to one neighbour |
| CHECK step 0 answered | 1/s per neighbour (burst 3) |
| Wrong code in an INTRO | counted against the player's IP, with the limits of wrong code above; then silence, even for a right code |
| Dial queue | 128 |

## A match, start to end
1. Both clients: HELLO (new nonce) -> CHALLENGE; OPEN (cookie, edition) -> WELCOME (token).
2. Owner: HOST -> STATE (role 1, id, code). Keeps sending PING every second.
3. Guest: LIST -> ROOMS, then ENTER by id; or ENTER by code -> STATE (role 2, slot, notice). The owner gets STATE with the slot.
4. Both exchange DATA.
5. Either: LEAVE (or the owner: KICK). The other gets STATE.

## Examples
One packet of each type, `NAME hex`, with made-up values. The tests check them against the code.

```examples
HELLO 4d54525301011000000102030405060708090a0b0c0d0e0f00000000000000000000000000000000
OPEN 4d54525301021100000102030405060708090a0b0c0d0e0fc0c1c2c3c4c5c6c7c8c9cacbcccdcecf01
PING 4d54525301030000a0a1a2a3a4a5a6a7a8a9aaabacadaeaf
LIST 4d54525301040100a0a1a2a3a4a5a6a7a8a9aaabacadaeaf00
HOST 4d54525301050500a0a1a2a3a4a5a6a7a8a9aaabacadaeaf00726f6f6d
ENTER_ID 4d54525301060900a0a1a2a3a4a5a6a7a8a9aaabacadaeaf005051525354555657
ENTER_CODE 4d54525301060700a0a1a2a3a4a5a6a7a8a9aaabacadaeaf01414243323334
KICK 4d54525301070200a0a1a2a3a4a5a6a7a8a9aaabacadaeaf0100
LEAVE 4d54525301080800a0a1a2a3a4a5a6a7a8a9aaabacadaeaf5051525354555657
DATA 4d54525301100500a0a1a2a3a4a5a6a7a8a9aaabacadaeaf68656c6c6f
CHALLENGE 4d54525301811000000102030405060708090a0b0c0d0e0fc0c1c2c3c4c5c6c7c8c9cacbcccdcecf
WELCOME 4d54525301821000000102030405060708090a0b0c0d0e0fa0a1a2a3a4a5a6a7a8a9aaabacadaeaf
VERSION 4d54525301830200000000000000000000000000000000000101
ROOMS 4d54525301841700a0a1a2a3a4a5a6a7a8a9aaabacadaeaf00010001505152535455565700000000000004726f6f6d
STATE_OWNER 4d54525301851600a0a1a2a3a4a5a6a7a8a9aaabacadaeaf02000100010050515253545556570641424332333400
STATE_GUEST 4d54525301851400a0a1a2a3a4a5a6a7a8a9aaabacadaeaf02000200010050515253545556570004726f6f6d
ERROR 4d54525301860200a0a1a2a3a4a5a6a7a8a9aaabacadaeaf0602
SERVERS 4d54525301090000a0a1a2a3a4a5a6a7a8a9aaabacadaeaf
SERVERLIST 4d54525301870700a0a1a2a3a4a5a6a7a8a9aaabacadaeaf015db8d822ceb8
MOVED 4d54525301880600a0a1a2a3a4a5a6a7a8a9aaabacadaeaf5db8d822ceb8
PEER 4d54525301207200000102030405060708090a0b0c0d0e0fc0c1c2c3c4c5c6c7c8c9cacbcccdcecf7776e870b93354f2a0b24c23f2a36cc4e80e223218c1b97926fdd018396a2b9b01007ca431ac15306e08449acabea03ba0095bd838cf66e652532e36f7d3a8faa0f2436fd85547e8df2dff0cb98c72d907569cd82c22e1db2eeae45e8d7046724500
PEER_OK 4d54525301212800000102030405060708090a0b0c0d0e0f8bb04e1c1b83dddf311f5bcddf7c50ede3c0802f47ec796e2a131cf41298d9f35db8d822ceb80100
HOST_ID 4d54525301050d00a0a1a2a3a4a5a6a7a8a9aaabacadaeaf02e0e1e2e3e4e5e6e7726f6f6d
MEET 4d545253010a1700a0a1a2a3a4a5a6a7a8a9aaabacadaeaf5db8d822ceb8e0e1e2e3e4e5e6e7005051525354555657
MOVED_OWNER 4d54525301880e00a0a1a2a3a4a5a6a7a8a9aaabacadaeaf5db8d822ceb8e0e1e2e3e4e5e6e7
KNOCK 4d54525301260000000102030405060708090a0b0c0d0e0f
CHECK 4d54525301245b00000102030405060708090a0b0c0d0e0f03000000005db8d822ceb8606162636465666768696a6b6c6d6e6f865278750dea5a2fe03b3c74720fd4768152b07abb8699a7ada4ac8bf00c3637b493165dfbea2e2bfbd0d7c3a6877fe38db4882d5b8d157eba5bfd3bd126da0b
INTRO 4d54525301255b00000102030405060708090a0b0c0d0e0f040000005db8d822ceb8e0e1e2e3e4e5e6e7005051525354555657ae3eecb0149e36aa8f19f641dfff344570ea7757d26785414c138eddf99913a5e07827190fa887525b7a9808bfa7247aeefd83bbbda09639860f46616a15690e
ANNOUNCE 4d54525301225400000102030405060708090a0b0c0d0e0f01000000000150515253545556570104726f6f6d84baa5de851e593187eb677dac05842bc04e97979e85dc9f0dc50331f20b322ff576e5d410b854f683f871d6de4260247d2f6a7d48683862b1b0a1ad591dd705
PEERS 4d54525301234b00000102030405060708090a0b0c0d0e0f02000000015db8d822ceb8d8b8ae5498872e9de948800a148bcaa8dcfb0a3fe1149bdddc1c6c9bbfa611118598ab6964309020c0763d930d475eaea7a1617c406c3e12f0c3d87a12d66d02
```

## For the game client
- **One socket** for every server: punching uses the port the first server sees.
- **Entering a room of another server:** MEET (zero ticket) to the current server and HELLO to the room's one, HELLO every 500 ms and MEET every 1 s. Always do this, without asking whether it is open.
- **2 s with no CHALLENGE** (the game itself gives up on a silent rival after about 3 s)**:** draw 8 bytes, send MEET with that ticket every 1 s and, on the current server, ENTER by id = ticket, for up to 10 s. So, to enter rooms, prefer to keep the session on an entry of the list. "No such room" in this period is normal.
- **A room's owner that gets a MOVED of 14 bytes:** accept only if the address is an entry of the list the game knows. Open a session there, HOST with bit 1, the ticket and the same notice; with the STATE from there, LEAVE on the old one. Ignore it if there is a guest already.
- **KNOCK** carries none of your keys: drop it.
- Keep the session on the first server until you are in the room.
- **Another server's room:** ROOMS carries its server's address (zeros: the current one). To join, open a session there (HELLO, OPEN) and only then ENTER.
- **MOVED:** open a session at the address given and repeat ENTER with the same code. Follow at most **one** MOVED per attempt.
- **An address from the network is not trusted:** take only internet IPv4 with port from 1024, unless the current server is private too. Send it only the 40-byte HELLO until the CHALLENGE arrives.
- **Latency:** the time from HELLO to CHALLENGE measures it. Measure once per server, not per room, and stay under 10 HELLO per second.
- **SERVERS** gives a list to keep and use when the entries fail.
- **Code:** 6 or 10 characters. Show the 10 in two groups of 5.
- **Where it fits:** under `metro_net_link_send()` and `metro_net_link_recv()` (`game/net_link.c`). The broadcast HELLO (`to` NULL) becomes HOST with the whole packet as the notice; the rest becomes DATA with the whole packet.
- **List:** each notice in ROOMS goes into the same reader, as if it came from the local network. The game wants a fresh notice within 10 s, so repeat LIST every 3 s.
- **Joining:** when sending JOIN, first ENTER; JOIN only follows after a STATE with role 2.
- **Checks that would get in the way today:** `from_our_net()` (`net_link.c`), the port per type, and 2 rooms per IP (`net_adhoc.c`), since every room comes from one address. Use one made-up address per room.
- **Always check** the source (the server's IP and port) and the key of every packet received. The server is untrusted too: check every length and count.
- **Owner:** KICK whoever holds the slot and sends no JOIN within 5 s, and whoever the player refuses.
- **Pace:** PING every 1 s. With no STATE for 5 s, warn; for 15 s, end.
