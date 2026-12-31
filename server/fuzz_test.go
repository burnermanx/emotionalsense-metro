package main

import (
	"bytes"
	"crypto/ed25519"
	"encoding/binary"
	"encoding/hex"
	"net/netip"
	"os"
	"strings"
	"testing"
	"time"
)

// The input is a sequence of operations. The first byte of each: bits 0-1 the address, bit 2 raw bytes
// instead of a well formed packet, bit 3 use the live room id, code and slot, bits 4-7 the clock step.
// A raw packet is a length byte and the bytes; a well formed one adds a type byte before them.
const (
	opRaw  = 4
	opLive = 8
)

var fuzzAddrs = [4]netip.AddrPort{addr(1, 1), addr(1, 2), addr(2, 1), addr(2, 2)}

var fuzzSteps = [16]time.Duration{0, 0, 0, 0, 0, 0, 0, 0, time.Millisecond, 10 * time.Millisecond,
	100 * time.Millisecond, time.Second, 5 * time.Second, 11 * time.Second, 16 * time.Second, 61 * time.Second}

func op(control, kind byte, body ...byte) []byte {
	return append([]byte{control, kind, byte(len(body))}, body...)
}

// flow is a whole match, used as a seed.
func flow() []byte {
	var b []byte
	for _, o := range [][]byte{
		op(0, kindOpen, 1, 1), op(2, kindOpen, 1, 1), // nonce, edition
		op(0, kindHost, 0, 'n'),
		op(2, kindList, 0),
		op(2|opLive, kindEnter, 0),
		op(0, kindData, 1, 2, 3), op(2, kindData, 4, 5),
		op(0|opLive, kindKick, 0, 0),
		op(2|0xd0|opLive, kindEnter, 1),
		op(2|opLive, kindLeave),
		op(0, kindPing),
		op(0|0xe0, kindPing),
	} {
		b = append(b, o...)
	}
	return b
}

func runFuzz(t *testing.T, in []byte) (relayed int) {
	h := &harness{now: time.Unix(1_800_000_000, 0)}
	h.s = newServer(2, 16000, func(p []byte, to netip.AddrPort) { h.log = append(h.log, sent{bytes.Clone(p), to}) })
	next := func(n int) []byte {
		n = min(n, len(in))
		b := in[:n]
		in = in[n:]
		return b
	}
	one := func() byte {
		if b := next(1); len(b) > 0 {
			return b[0]
		}
		return 0
	}
	for len(in) > 0 {
		control := one()
		from := fuzzAddrs[control&3]
		if d := fuzzSteps[control>>4]; d > 0 {
			h.now = h.now.Add(d)
			before := map[netip.AddrPort]bool{}
			for a := range h.s.sessions {
				before[a] = true
			}
			h.log = nil
			h.s.tick(h.now)
			for _, m := range h.log {
				if !before[m.to] {
					t.Fatalf("tick sent to a stranger %v", m.to)
				}
			}
			check(t, h.s)
		}
		var p []byte
		if control&opRaw != 0 {
			p = bytes.Clone(next(int(one())))
		} else {
			kind := one()
			p = wellFormed(h, from, kind, bytes.Clone(next(int(one()))), control&opLive != 0)
		}
		request := bytes.Clone(p)
		c := h.s.sessions[from]
		var peer *session
		if c != nil {
			peer = peerOf(c)
		}
		h.log = nil
		h.s.handle(p, from, h.now)
		check(t, h.s)
		replies := 0
		for _, m := range h.log {
			if len(m.p) > 1200 {
				t.Fatalf("%d bytes sent", len(m.p))
			}
			if h.s.sessions[m.to] == nil {
				replies++
				if m.to != from || len(m.p) > len(request) {
					t.Fatalf("unproven %v got %d bytes for %d from %v", m.to, len(m.p), len(request), from)
				}
			}
			if m.p[5] == kindData {
				if peer == nil || request[5] != kindData || m.to != peer.addr || !bytes.Equal(m.p[8:headerLen], peer.token[:]) ||
					!bytes.Equal(m.p[headerLen:], request[headerLen:]) {
					t.Fatalf("DATA to someone else: %x", m.p)
				}
				relayed++
			}
		}
		if replies > 1 {
			t.Fatalf("%d replies to an unproven address", replies)
		}
	}
	return
}

// wellFormed gets past the door: the right key for the address and, for OPEN, a right cookie.
func wellFormed(h *harness, from netip.AddrPort, kind byte, body []byte, live bool) []byte {
	c := h.s.sessions[from]
	var key []byte
	if c != nil {
		key = c.token[:]
	}
	arg := func(i int) byte {
		if i < len(body) {
			return body[i]
		}
		return 0
	}
	switch kind {
	case kindHello:
		return packet(kind, nonceOf(arg(0)), make([]byte, 16))
	case kindOpen:
		nonce := nonceOf(arg(0))
		cookie := h.s.cookie(from, nonce, h.now.Unix()/cookiePeriod)
		return packet(kind, nonce, append(cookie, arg(1)))
	}
	if live && len(h.s.rooms) > 0 {
		r := h.s.rooms[int(arg(0)/2)%len(h.s.rooms)]
		if c != nil && c.room != nil && kind != kindEnter {
			r = c.room
		}
		switch kind {
		case kindEnter:
			if arg(0)&1 == 0 {
				body = append([]byte{0}, r.id[:]...)
			} else {
				body = append([]byte{1}, r.code...)
			}
		case kindLeave:
			body = r.id[:]
		case kindKick:
			body = []byte{byte(r.slot), byte(r.slot >> 8)}
		}
	}
	return packet(kind, key, body)
}

func check(t *testing.T, s *server) {
	if len(s.sessions) > maxSessions || len(s.rooms) > s.maxRooms {
		t.Fatalf("%d sessions, %d rooms", len(s.sessions), len(s.rooms))
	}
	open := map[*room]bool{}
	for _, r := range s.rooms {
		open[r] = true
		if r.owner == nil || s.sessions[r.owner.addr] != r.owner || r.owner.room != r || r.owner == r.guest {
			t.Fatal("room without a live owner")
		}
		if g := r.guest; g != nil && (s.sessions[g.addr] != g || g.room != r || r.slot == 0) {
			t.Fatal("bad guest")
		}
	}
	for a, c := range s.sessions {
		if c.addr != a || c.room != nil && (!open[c.room] || c.room.owner != c && c.room.guest != c) {
			t.Fatal("session points to a room it is not in")
		}
	}
}

func FuzzHandle(f *testing.F) {
	f.Add(flow())
	doc, err := os.ReadFile("PROTOCOL.md")
	if err != nil {
		f.Fatal(err)
	}
	_, block, _ := strings.Cut(string(doc), "```examples\n")
	block, _, _ = strings.Cut(block, "```")
	for _, line := range strings.Split(strings.TrimSpace(block), "\n") {
		_, h, _ := strings.Cut(line, " ")
		p, err := hex.DecodeString(h)
		if err != nil {
			f.Fatal(err)
		}
		f.Add(append([]byte{opRaw, byte(len(p))}, p...))
	}
	f.Fuzz(func(t *testing.T, in []byte) { runFuzz(t, in) })
}

// The seed must reach the relay, or the fuzzer never gets past the door.
func TestFuzzSeedRelays(t *testing.T) {
	if n := runFuzz(t, flow()); n != 2 {
		t.Fatalf("%d packets relayed by the seed flow", n)
	}
}

// The mesh. Each operation: control byte (bits 0-1 the address, bit 2 raw bytes, bit 3 spoil a byte,
// bits 4-7 the clock step), then for a well formed packet its kind, an argument and, with bit 3, where
// to spoil and how.
var meshFuzzAddrs = [4]netip.AddrPort{
	netip.MustParseAddrPort("20.0.0.1:47310"), // the list's entry
	netip.MustParseAddrPort("20.0.0.2:47310"),
	netip.MustParseAddrPort("20.0.0.2:47311"),
	netip.MustParseAddrPort("10.0.0.1:47310"), // never a neighbour
}

var meshFuzzTargets = []netip.AddrPort{meshFuzzAddrs[0], meshFuzzAddrs[1], meshFuzzAddrs[2], meshFuzzAddrs[3],
	netip.MustParseAddrPort("20.0.0.3:47310"), netip.MustParseAddrPort("127.0.0.1:47310"),
	netip.MustParseAddrPort("224.0.0.1:47310"), netip.MustParseAddrPort("20.0.0.4:53")}

const (
	fzHello = iota
	fzPeer
	fzPeerOK
	fzAnnounce
	fzPeers
	fzChallenge
	fzOpen
	fzHost
	fzList
	fzEnter
	fzServers
	fzCheck
	fzIntro
	fzKnock
	fzMeet
	fzKinds
)

func meshFlow() []byte {
	var b []byte
	for _, o := range [][3]byte{
		{0xb0, fzChallenge, 0}, {0, fzPeerOK, 0}, {0, fzAnnounce, 3},
		{1, fzHello, 0}, {1, fzPeer, 0}, {1, fzAnnounce, 20}, {0xb1, fzPeers, 0xff},
		{3, fzOpen, 0}, {3, fzHost, 0}, {3, fzList, 0}, {3, fzServers, 0}, {3, fzEnter, 0},
		{1, fzCheck, 1}, {1, fzCheck, 0x10}, {1, fzIntro, 0}, {1, fzIntro, 1}, {3, fzMeet, 0}, {0, fzKnock, 0},
	} {
		b = append(b, o[:]...)
	}
	return b
}

func runMeshFuzz(t *testing.T, in []byte) *server {
	now := time.Unix(1_800_000_000, 0)
	var log []sent
	s := newServer(2, 16000, func(p []byte, to netip.AddrPort) { log = append(log, sent{bytes.Clone(p), to}) })
	s.mesh = newMesh(keyAt(nth(1)))
	var keys [4]ed25519.PrivateKey
	var numbers [4]uint32
	approved := map[[32]byte]bool{}
	for i := range keys {
		keys[i] = ed25519.NewKeyFromSeed(bytes.Repeat([]byte{byte(i + 1)}, ed25519.SeedSize))
		if i < 3 { // the last one is a server nobody approved
			approved[[32]byte(keys[i].Public().(ed25519.PublicKey))] = true
		}
	}
	s.mesh.updates <- netList{entries: meshFuzzAddrs[:1], keys: approved}
	next := func(n int) []byte {
		n = min(n, len(in))
		b := in[:n]
		in = in[n:]
		return b
	}
	one := func() byte {
		if b := next(1); len(b) > 0 {
			return b[0]
		}
		return 0
	}
	// the addresses that answered something only their owner saw
	proven := func(a netip.AddrPort) bool {
		d := s.mesh.dial(a)
		return s.sessions[a] != nil || s.mesh.node(a) != nil || d != nil && d.state >= dialPeer
	}
	invariants := func() {
		check(t, s)
		m := s.mesh
		others := 0
		for _, n := range m.nodes {
			if !n.entry {
				others++
			}
			if len(n.rooms) > maxNodeRooms || !n.active && len(n.rooms) > 0 || !allowed(n.addr, false) {
				t.Fatalf("node %v: active %v, %d rooms", n.addr, n.active, len(n.rooms))
			}
		}
		if len(m.nodes) > maxNodes || others > maxNodes-entryPlaces || len(m.dials) > maxDials {
			t.Fatalf("%d nodes, %d dials", len(m.nodes), len(m.dials))
		}
		for _, x := range log {
			if len(x.p) > 1200 {
				t.Fatalf("%d bytes sent", len(x.p))
			}
			mesh := x.p[5] == kindHello || x.p[5] >= kindPeer && x.p[5] <= kindPeers ||
				x.p[5] == kindCheck || x.p[5] == kindIntro || x.p[5] == kindKnock
			if mesh && !allowed(x.to, false) {
				t.Fatalf("%#x to %v", x.p[5], x.to)
			}
		}
	}
	// KNOCK goes where there may be nobody: a small packet, 5 a second at most.
	started, knocks := now, 0
	tick := func() {
		log = nil
		s.tick(now)
		hellos := 0
		for _, x := range log {
			if !proven(x.to) {
				if x.p[5] != kindHello || len(x.p) != 40 {
					t.Fatalf("tick sent %#x to a stranger %v", x.p[5], x.to)
				}
				hellos++
			}
		}
		if hellos > 5 {
			t.Fatal(hellos, "HELLOs in a tick")
		}
		invariants()
	}
	tick()
	for len(in) > 0 {
		control := one()
		i := control & 3
		from := meshFuzzAddrs[i]
		if d := fuzzSteps[control>>4]; d > 0 {
			now = now.Add(d)
			tick()
		}
		var p []byte
		if control&opRaw != 0 {
			p = bytes.Clone(next(int(one())))
		} else {
			kind, arg := one()%fzKinds, one()
			var spoilAt, spoil byte
			if control&opLive != 0 {
				spoilAt, spoil = one(), one()
			}
			nonce := nonceOf(i + 1)
			d, n := s.mesh.dial(from), s.mesh.node(from)
			if d != nil && d.state != dialIdle {
				nonce = d.nonce[:]
			}
			var token []byte
			if c := s.sessions[from]; c != nil {
				token = c.token[:]
			}
			pub := []byte(keys[i].Public().(ed25519.PublicKey))
			cookie := s.cookie(from, nonce, now.Unix()/cookiePeriod)
			signed := func(kind byte, list []byte) []byte {
				if arg&0x80 == 0 || kind == kindPeers { // else: an old number
					numbers[i]++
				}
				if spoil != 0 && spoilAt&1 != 0 { // before the signature
					list[int(spoilAt/2)%len(list)] ^= spoil
					spoil = 0
				}
				use := nonce
				if n != nil {
					use = n.nonces[n.latest][:]
				}
				return signedPacket(kind, use, numbers[i], list, keys[i], s.mesh.pub)
			}
			ref := func() []byte { // the first room, by id or by code
				if len(s.rooms) == 0 {
					return byID([8]byte{})
				}
				if arg&0x20 != 0 {
					return append([]byte{1}, s.rooms[0].code...)
				}
				return byID(s.rooms[0].id)
			}
			switch kind {
			case fzHello:
				p = packet(kindHello, nonce, make([]byte, 16))
			case fzPeer:
				p = peerPacket(nonce, cookie, keys[i], meshVersion+uint16(arg>>5))
				if arg&0x1f == 1 {
					copy(p[headerLen+keyLen:], s.mesh.pub)
				}
			case fzPeerOK:
				p = packet(kindPeerOK, nonce, binary.LittleEndian.AppendUint16(appendAddr(pub, netip.AddrPort{}), meshVersion+uint16(arg>>5)))
			case fzAnnounce:
				var rooms []remote
				for j := range int(arg&0x7f) % (announceRooms + 1) {
					rooms = append(rooms, remote{[8]byte{i, byte(j), arg / 16}, 1, []byte{'r'}})
				}
				p = signed(kindAnnounce, announceList(arg&0x40 != 0, rooms))
			case fzPeers:
				var addrs []netip.AddrPort
				for j, a := range meshFuzzTargets {
					if arg&(1<<j) != 0 {
						addrs = append(addrs, a)
					}
				}
				p = signed(kindPeers, serverList(addrs))
			case fzChallenge:
				p = packet(kindChallenge, nonce, cookie)
			case fzOpen:
				p = packet(kindOpen, nonce, append(cookie, 1))
			case fzHost:
				body := []byte{arg & 1, 'h'}
				if arg&4 != 0 {
					body = append([]byte{optID}, bytes.Repeat([]byte{arg & 8}, 8)...)
				}
				p = packet(kindHost, token, body)
			case fzList:
				p = packet(kindList, token, []byte{arg % 3})
			case fzEnter:
				code := "AAAAAAAAAA"
				if other := s.mesh.node(meshFuzzAddrs[arg&3]); other != nil && other.prefix != "" {
					code = other.prefix + "AAAAAA"
				}
				p = packet(kindEnter, token, append([]byte{1}, code...))
			case fzServers:
				p = packet(kindServers, token, nil)
			case fzCheck: // bits 0-2 the address, bit 4 the step
				list := appendAddr([]byte{arg >> 4 & 1}, meshFuzzTargets[arg&7])
				p = signed(kindCheck, append(list, s.mesh.reach.nonce[:]...))
			case fzIntro:
				p = signed(kindIntro, meetBody(meshFuzzTargets[arg&7], bytes.Repeat([]byte{arg & 8}, ticketLen), ref()))
			case fzKnock:
				p = packet(kindKnock, s.mesh.reach.nonce[:], nil)
			case fzMeet:
				p = packet(kindMeet, token, meetBody(meshFuzzAddrs[arg&3], bytes.Repeat([]byte{arg & 8}, ticketLen), ref()))
			}
			if spoil != 0 {
				p[int(spoilAt)%len(p)] ^= spoil
			}
		}
		request, kind5 := len(p), byte(0)
		if len(p) > 5 {
			kind5 = p[5]
		}
		log = nil
		s.handle(p, from, now)
		invariants()
		replies := 0
		now5 := 0
		for _, x := range log {
			if x.p[5] == kindKnock {
				now5++
				knocks++
				if len(x.p) != headerLen || request > 5 && kind5 == kindKnock {
					t.Fatalf("KNOCK of %d bytes, answering %#x", len(x.p), kind5)
				}
				continue
			}
			if !proven(x.to) {
				replies++
				if x.to != from || len(x.p) > request {
					t.Fatalf("unproven %v got %d bytes for %d from %v", x.to, len(x.p), request, from)
				}
			}
		}
		if now5 > 5 || knocks > 5+5*int(now.Sub(started)/time.Second+1) {
			t.Fatal(now5, knocks, "KNOCKs")
		}
		if now5 > 5 || knocks > 5+5*int(now.Sub(started)/time.Second+1) {
			t.Fatal(now5, knocks, "KNOCKs")
		}
		if replies > 1 {
			t.Fatalf("%d replies to an unproven address", replies)
		}
	}
	return s
}

func FuzzMesh(f *testing.F) {
	f.Add(meshFlow())
	f.Add(append(meshFlow(), 0xd0, fzAnnounce, 0)) // and everyone expires
	f.Fuzz(func(t *testing.T, in []byte) { runMeshFuzz(t, in) })
}

// The seed must get two neighbours active, or the fuzzer never gets past the door.
func TestMeshFuzzSeed(t *testing.T) {
	s := runMeshFuzz(t, meshFlow())
	if len(s.mesh.active()) != 2 || len(s.sessions) != 1 || len(s.rooms) != 1 {
		t.Fatal(len(s.mesh.active()), len(s.sessions), len(s.rooms))
	}
}
