package main

import (
	"bytes"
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
