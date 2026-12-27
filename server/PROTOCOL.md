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
| `0x05` | HOST | client | token | options 1 (bit 0 = private, the others zero), notice 1 to 64 |
| `0x06` | ENTER | client | token | 0 + room id 8, or 1 + code of 1 to 12 characters |
| `0x07` | KICK | client (owner) | token | slot u16 |
| `0x08` | LEAVE | client | token | room id 8 |
| `0x10` | DATA | both | token of the receiver or sender | 1 to 512, opaque |
| `0x81` | CHALLENGE | server | nonce | cookie 16 |
| `0x82` | WELCOME | server | nonce | token 16 |
| `0x83` | VERSION | server | zeros | lowest and highest version accepted, 1 + 1 |
| `0x84` | ROOMS | server | token | page 1, total u16, count 1, then for each room: id 8, length 1, notice |
| `0x85` | STATE | server | token | number u16, role 1, reason 1, slot u16, id 8, length 1 + code, length 1 + notice |
| `0x86` | ERROR | server | token (nonce when it answers OPEN) | refused type 1, reason 1 |

- **Role:** 0 in no room, 1 owner, 2 guest. **Slot:** 0 = no guest; each new guest takes the next number (0 is skipped).
- **Reason of the last change (STATE):** 0 none, 1 you left, 2 the other one left, 3 the other one went silent, 4 removed by the owner.
- **ERROR reason:** 1 already in another room, 2 no such room (also a wrong code), 3 busy, 4 server full, 5 too many from your address, 6 too many wrong codes, 7 another edition.
- The code is only in the owner's STATE, the notice only in the guest's. Role 0 has a zero id, no code and no notice.
- Edition: 1 = CE_KR, 2 = BS_KR.
- A client packet is at most 536 bytes. ROOMS is the only packet that may be longer (up to 1196).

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
6. **LIST** returns only public rooms of the same edition with no guest, oldest first, 16 per page, with the total. Game version and rules stay in the notice, and the game warns about them.
7. **DATA** swaps the sender's token for the receiver's and forwards the same buffer. With no peer it is dropped. The server never tells an address, not even in ERROR.
8. **Loss:** 15 s without a valid packet ends the session. The owner's room closes; a guest's slot opens again. The other one gets STATE with reason 3.
9. **Ids and tokens** come from the system's random source. **Code:** 6 characters from `23456789ABCDEFGHJKLMNPQRSTUVWXYZ` (30 bits), unique among open rooms. ENTER by id of a private room answers "no such room".

## Limits
Above a rate limit a packet is dropped without a reply.

| Limit | Value |
|---|---|
| Sessions | 1024 in all, 16 per IP |
| Rooms | `METRO_MAX_ROOMS`, 4 per IP |
| Outgoing bandwidth | `METRO_MAX_KBPS`. Above it, on average, **new rooms are refused** (reason 4); matches are not cut |
| HELLO | 10/s per IP (burst 20), 2000/s in all |
| OPEN | 2000/s in all |
| DATA, per session | 240/s (burst 240) and 32 KiB/s of datagram (burst 64 KiB) |
| Other types, per session | 10/s (burst 20); LIST costs 5 |
| Wrong code | 5 per IP, 1 back every 12 s, and 10/s in all. With none left, every ENTER by code is refused |
| After a KICK | the removed IP cannot return to that room for 10 s (reason 3) |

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
ROOMS 4d54525301841100a0a1a2a3a4a5a6a7a8a9aaabacadaeaf00010001505152535455565704726f6f6d
STATE_OWNER 4d54525301851600a0a1a2a3a4a5a6a7a8a9aaabacadaeaf02000100010050515253545556570641424332333400
STATE_GUEST 4d54525301851400a0a1a2a3a4a5a6a7a8a9aaabacadaeaf02000200010050515253545556570004726f6f6d
ERROR 4d54525301860200a0a1a2a3a4a5a6a7a8a9aaabacadaeaf0602
```

## For the game client
- **Where it fits:** under `metro_net_link_send()` and `metro_net_link_recv()` (`game/net_link.c`). The broadcast HELLO (`to` NULL) becomes HOST with the whole packet as the notice; the rest becomes DATA with the whole packet.
- **List:** each notice in ROOMS goes into the same reader, as if it came from the local network. The game wants a fresh notice within 10 s, so repeat LIST every 3 s.
- **Joining:** when sending JOIN, first ENTER; JOIN only follows after a STATE with role 2.
- **Checks that would get in the way today:** `from_our_net()` (`net_link.c`), the port per type, and 2 rooms per IP (`net_adhoc.c`), since every room comes from one address. Use one made-up address per room.
- **Always check** the source (the server's IP and port) and the key of every packet received. The server is untrusted too: check every length and count.
- **Owner:** KICK whoever holds the slot and sends no JOIN within 5 s, and whoever the player refuses.
- **Pace:** PING every 1 s. With no STATE for 5 s, warn; for 15 s, end.
