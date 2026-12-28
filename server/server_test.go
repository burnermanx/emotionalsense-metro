package main

import (
	"bytes"
	"encoding/binary"
	"fmt"
	"net/netip"
	"testing"
	"time"
)

type sent struct {
	p  []byte
	to netip.AddrPort
}

func (m sent) String() string { return fmt.Sprintf("%v:%x", m.to, m.p) }

// harness runs a server with no socket and a clock that only moves when told.
type harness struct {
	*testing.T
	s   *server
	now time.Time
	log []sent
}

func newHarness(t *testing.T) *harness {
	h := &harness{T: t, now: time.Unix(1_800_000_000, 0)}
	h.s = newServer(100, 16000, func(p []byte, to netip.AddrPort) { h.log = append(h.log, sent{bytes.Clone(p), to}) })
	h.s.tick(h.now)
	return h
}

// do hands one datagram to the server and returns what it sent.
func (h *harness) do(from netip.AddrPort, p []byte) []sent {
	h.log = nil
	h.s.handle(bytes.Clone(p), from, h.now)
	return h.log
}

func (h *harness) tick(d time.Duration) []sent {
	h.log = nil
	h.now = h.now.Add(d)
	h.s.tick(h.now)
	return h.log
}

func addr(ip, port int) netip.AddrPort {
	return netip.AddrPortFrom(netip.AddrFrom4([4]byte{10, byte(ip >> 16), byte(ip >> 8), byte(ip)}), uint16(port))
}

type client struct {
	h     *harness
	addr  netip.AddrPort
	token []byte
}

func nonceOf(b byte) []byte { return bytes.Repeat([]byte{b}, keyLen) }

func (h *harness) cookieFor(from netip.AddrPort, nonce []byte) []byte {
	out := h.do(from, packet(kindHello, nonce, make([]byte, 16)))
	if len(out) != 1 {
		h.Fatalf("HELLO from %v: %d replies", from, len(out))
	}
	_, _, body, ok := parse(out[0].p)
	if !ok || out[0].p[5] != kindChallenge || len(out[0].p) != 40 || out[0].to != from {
		h.Fatalf("bad CHALLENGE %x", out[0].p)
	}
	return body
}

func (h *harness) openRaw(from netip.AddrPort, nonce []byte, edition byte) []sent {
	return h.do(from, packet(kindOpen, nonce, append(bytes.Clone(h.cookieFor(from, nonce)), edition)))
}

func (h *harness) open(from netip.AddrPort, edition byte) *client {
	h.now = h.now.Add(100 * time.Millisecond) // stay under the HELLO limit of one address
	out := h.openRaw(from, nonceOf(1), edition)
	if len(out) != 1 || out[0].p[5] != kindWelcome {
		h.Fatalf("OPEN from %v: %v", from, out)
	}
	return &client{h, from, bytes.Clone(out[0].p[headerLen:])}
}

func (c *client) send(kind byte, body ...byte) []sent {
	return c.h.do(c.addr, packet(kind, c.token, body))
}

type view struct {
	number       uint16
	role, reason byte
	slot         uint16
	id           [8]byte
	code, notice string
}

func readState(p []byte) view {
	b := p[headerLen:]
	v := view{number: binary.LittleEndian.Uint16(b), role: b[2], reason: b[3], slot: binary.LittleEndian.Uint16(b[4:]), id: [8]byte(b[6:14])}
	n := int(b[14])
	v.code = string(b[15 : 15+n])
	v.notice = string(b[16+n : 16+n+int(b[15+n])])
	return v
}

// stateOf picks the STATE sent to c, failing if there is none.
func (c *client) stateOf(out []sent) view {
	c.h.Helper()
	for _, m := range out {
		if m.to == c.addr && m.p[5] == kindState {
			if !bytes.Equal(m.p[8:headerLen], c.token) {
				c.h.Fatal("STATE with another token")
			}
			return readState(m.p)
		}
	}
	c.h.Fatalf("no STATE for %v in %v", c.addr, out)
	return view{}
}

func (c *client) refused(out []sent, kind, reason byte) {
	c.h.Helper()
	want := sent{packet(kindError, c.token, []byte{kind, reason}), c.addr}
	if len(out) != 1 || out[0].to != want.to || !bytes.Equal(out[0].p, want.p) {
		c.h.Fatalf("want ERROR %d, got %v", reason, out)
	}
}

func (c *client) state() view { return c.stateOf(c.send(kindPing)) }
func (c *client) host(opts byte, n string) []sent {
	return c.send(kindHost, append([]byte{opts}, n...)...)
}
func (c *client) enterID(id [8]byte) []sent { return c.send(kindEnter, append([]byte{0}, id[:]...)...) }
func (c *client) enterCode(s string) []sent { return c.send(kindEnter, append([]byte{1}, s...)...) }
func (c *client) kick(slot uint16) []sent   { return c.send(kindKick, byte(slot), byte(slot>>8)) }
func (c *client) leave(id [8]byte) []sent   { return c.send(kindLeave, id[:]...) }

func (c *client) list(page byte) (total int, rooms []listing) {
	c.h.now = c.h.now.Add(time.Second)
	out := c.send(kindList, page)
	if len(out) != 1 || out[0].p[5] != kindRooms {
		c.h.Fatalf("LIST: %v", out)
	}
	if _, _, _, ok := parse(out[0].p); !ok {
		c.h.Fatal("ROOMS refused by the reader")
	}
	b := out[0].p[headerLen:]
	total = int(binary.LittleEndian.Uint16(b[1:]))
	for i, n := 4, int(b[3]); n > 0; n-- {
		r := listing{id: [8]byte(b[i:])}
		if a := readAddr(b[i+8:]); a.Port() != 0 {
			r.addr = a
		}
		r.notice = b[i+15 : i+15+int(b[i+14])]
		i += 15 + len(r.notice)
		rooms = append(rooms, r)
	}
	return
}

func TestSpoofedAddress(t *testing.T) {
	h := newHarness(t)
	a, nonce := addr(1, 1000), nonceOf(1)
	cookie := h.cookieFor(a, nonce)
	if len(h.s.sessions) != 0 {
		t.Fatal("HELLO made a session")
	}
	open := packet(kindOpen, nonce, append(bytes.Clone(cookie), 1))
	other := packet(kindOpen, nonceOf(2), append(bytes.Clone(cookie), 1))
	for name, out := range map[string][]sent{
		"other IP":    h.do(addr(2, 1000), open),
		"other port":  h.do(addr(1, 1001), open),
		"other nonce": h.do(a, other),
	} {
		if len(out) != 0 {
			t.Errorf("%s: answered %v", name, out)
		}
	}
	h.now = h.now.Add(61 * time.Second)
	if out := h.do(a, open); len(out) != 0 || len(h.s.sessions) != 0 {
		t.Errorf("old cookie: %v", out)
	}
	for _, from := range []netip.AddrPort{addr(1, 0), netip.MustParseAddrPort("224.0.0.1:9"), netip.MustParseAddrPort("0.0.0.0:9"), netip.MustParseAddrPort("255.255.255.255:9")} {
		if out := h.do(from, packet(kindHello, nonce, make([]byte, 16))); len(out) != 0 {
			t.Errorf("%v answered", from)
		}
	}
	// another version: VERSION only to a HELLO of at least its size; a server's packet: nothing
	v := packet(kindHello, nonce, make([]byte, 16))
	v[4] = 2
	if out := h.do(a, v); len(out) != 1 || !bytes.Equal(out[0].p, packet(kindVersion, nil, []byte{1, 1})) {
		t.Errorf("VERSION: %v", out)
	}
	if out := h.do(a, v[:25]); len(out) != 0 {
		t.Errorf("short HELLO of another version answered")
	}
	for kind := kindChallenge; kind <= kindError; kind++ {
		if out := h.do(a, packet(kind, nonce, make([]byte, sizes[kind][0]))); len(out) != 0 {
			t.Errorf("server packet %#x answered", kind)
		}
	}
}

func TestRepeats(t *testing.T) {
	h := newHarness(t)
	a := addr(1, 1000)
	w1 := h.openRaw(a, nonceOf(1), 1)
	w2 := h.openRaw(a, nonceOf(1), 1)
	if !bytes.Equal(w1[0].p, w2[0].p) {
		t.Fatal("repeated OPEN gave another token")
	}
	owner := &client{h, a, w1[0].p[headerLen:]}
	guest := h.open(addr(2, 1000), 1)
	same := func(c *client, before view, out []sent) {
		t.Helper()
		after := c.stateOf(out)
		before.number, after.number = 0, 0
		if before != after {
			t.Errorf("repeat changed the state: %+v -> %+v", before, after)
		}
	}
	first := owner.stateOf(owner.host(0, "n"))
	same(owner, first, owner.host(0, "n"))
	if len(h.s.rooms) != 1 {
		t.Fatal("repeated HOST made another room")
	}
	in := guest.stateOf(guest.enterID(first.id))
	same(guest, in, guest.enterID(first.id))
	same(guest, in, guest.enterCode(first.code))
	guest.refused(guest.host(0, "x"), kindHost, errInRoom)
	o := owner.state()
	if o.role != roleOwner || o.slot != 1 || in.role != roleGuest || in.notice != "n" || in.code != "" || o.code != first.code || o.notice != "" {
		t.Fatalf("owner %+v guest %+v", o, in)
	}
	out := owner.host(optPrivate, "new")
	if guest.stateOf(out).notice != "new" || h.s.rooms[0].private {
		t.Error("HOST again should only change the notice")
	}
	if n := guest.state().number; n <= in.number {
		t.Error("STATE number did not grow")
	}

	out = owner.kick(1)
	if k := guest.stateOf(out); k.role != roleNone || k.reason != whyKicked || k.id != [8]byte{} {
		t.Fatalf("kicked: %+v", k)
	}
	gone := owner.stateOf(out)
	same(owner, gone, owner.kick(1))
	guest.refused(guest.enterID(first.id), kindEnter, errBusy)
	h.now = h.now.Add(11 * time.Second)
	owner.state()
	if v := guest.stateOf(guest.enterID(first.id)); v.slot != 2 {
		t.Fatalf("second guest in slot %d", v.slot)
	}
	if v := owner.stateOf(owner.kick(1)); v.slot != 2 {
		t.Error("late KICK removed the next guest")
	}

	left := guest.stateOf(guest.leave(first.id))
	if left.role != roleNone || left.reason != whyYouLeft || owner.state().reason != whyPeerLeft {
		t.Fatalf("LEAVE: %+v", left)
	}
	same(guest, left, guest.leave(first.id))
	owner.leave(first.id)
	second := owner.stateOf(owner.host(0, "n2"))
	same(owner, second, owner.leave(first.id))
	if len(h.s.rooms) != 1 {
		t.Error("late LEAVE closed the next room")
	}
}

func TestNewNonce(t *testing.T) {
	h := newHarness(t)
	owner, guest := h.open(addr(1, 1), 1), h.open(addr(2, 1), 1)
	id := owner.stateOf(owner.host(0, "n")).id
	guest.enterID(id)
	out := h.openRaw(owner.addr, nonceOf(9), 1)
	if v := guest.stateOf(out); v.role != roleNone || v.reason != whyPeerLeft {
		t.Errorf("guest: %+v", v)
	}
	if len(h.s.sessions) != 2 || len(h.s.rooms) != 0 {
		t.Errorf("%d sessions, %d rooms", len(h.s.sessions), len(h.s.rooms))
	}
	if out := owner.send(kindPing); len(out) != 0 {
		t.Error("old token answered")
	}
}

func TestToken(t *testing.T) {
	h := newHarness(t)
	a, b := h.open(addr(1, 1), 1), h.open(addr(2, 1), 1)
	if out := h.do(b.addr, packet(kindPing, a.token, nil)); len(out) != 0 {
		t.Error("token from another address answered")
	}
	if out := h.do(addr(3, 1), packet(kindPing, a.token, nil)); len(out) != 0 {
		t.Error("token from an unknown address answered")
	}
	wrong := bytes.Clone(a.token)
	wrong[15] ^= 1
	if out := h.do(a.addr, packet(kindHost, wrong, []byte{0, 'x'})); len(out) != 0 || len(h.s.rooms) != 0 {
		t.Error("wrong token accepted")
	}
}

func TestPublicRooms(t *testing.T) {
	h := newHarness(t)
	me, other := h.open(addr(1, 1), 1), h.open(addr(2, 1), 2)
	var ids [][8]byte
	for i := range 40 {
		o := h.open(addr(100+i, 1), 1)
		ids = append(ids, o.stateOf(o.host(0, string(rune('a'+i%26)))).id)
	}
	var got [][8]byte
	for page, want := range []int{14, 14, 12, 0} {
		total, rooms := me.list(byte(page))
		if total != 40 || len(rooms) != want {
			t.Fatalf("page %d: %d of %d", page, len(rooms), total)
		}
		for _, r := range rooms {
			got = append(got, r.id)
		}
	}
	for i := range ids { // creation order, none twice
		if got[i] != ids[i] {
			t.Fatalf("room %d out of order", i)
		}
	}
	if total, _ := other.list(0); total != 0 {
		t.Error("edition 2 sees edition 1")
	}
	me.enterID(ids[0])
	if total, rooms := me.list(0); total != 39 || rooms[0].id != ids[1] {
		t.Errorf("room with a guest still listed: %d", total)
	}
	other.refused(other.enterID(ids[1]), kindEnter, errEdition)
}

func TestPrivateRoom(t *testing.T) {
	h := newHarness(t)
	owner, guest, other, late := h.open(addr(1, 1), 1), h.open(addr(2, 1), 1), h.open(addr(3, 1), 2), h.open(addr(4, 1), 1)
	v := owner.stateOf(owner.host(optPrivate, "n"))
	if len(v.code) != codeLen {
		t.Fatalf("code %q", v.code)
	}
	if total, _ := guest.list(0); total != 0 {
		t.Error("private room listed")
	}
	guest.refused(guest.enterID(v.id), kindEnter, errNoRoom)
	other.refused(other.enterCode(v.code), kindEnter, errEdition)
	if guest.stateOf(guest.enterCode(v.code)).role != roleGuest {
		t.Error("code did not enter")
	}
	late.refused(late.enterCode(v.code), kindEnter, errBusy)
}

func TestCodeGuessing(t *testing.T) {
	h := newHarness(t)
	owner := h.open(addr(1, 1), 1)
	code := owner.stateOf(owner.host(optPrivate, "n")).code
	wrong := "222222"
	if code == wrong {
		wrong = "333333"
	}
	a := h.open(addr(2, 1), 1)
	for range 5 {
		a.refused(a.enterCode(wrong), kindEnter, errNoRoom)
	}
	b := h.open(addr(2, 2), 1) // same IP, another session
	b.refused(b.enterCode(wrong), kindEnter, errBadCodes)
	b.refused(b.enterCode(code), kindEnter, errBadCodes)
	h.now = h.now.Add(12 * time.Second)
	owner.state()
	if b.stateOf(b.enterCode(code)).role != roleGuest {
		t.Error("the bucket did not come back")
	}
	// 200 wrong codes a second in all, from any number of addresses
	var guessers []*client
	taken := map[uint64]bool{} // the per-address buckets are hashed with a random seed: no two here may share one
	free := func(a netip.AddrPort) bool {
		slot := h.s.slot(a.Addr())
		defer func() { taken[slot] = true }()
		return !taken[slot]
	}
	free(addr(1, 1))
	free(addr(2, 1))
	free(addr(9, 1))
	for i := 10; len(guessers) < allCodesRate/5; i++ {
		if free(addr(i, 1)) {
			guessers = append(guessers, h.open(addr(i, 1), 1))
		}
	}
	e := h.open(addr(9, 1), 1)
	h.now = h.now.Add(2 * time.Second) // the shared bucket is full again
	for _, g := range guessers {
		for range 5 {
			g.refused(g.enterCode(wrong), kindEnter, errNoRoom)
		}
	}
	e.refused(e.enterCode(wrong), kindEnter, errBadCodes)
}

func TestSilence(t *testing.T) {
	h := newHarness(t)
	owner, guest := h.open(addr(1, 1), 1), h.open(addr(2, 1), 1)
	id := owner.stateOf(owner.host(0, "n")).id
	guest.enterID(id)
	h.tick(10 * time.Second)
	owner.state()
	out := h.tick(5 * time.Second) // the guest has been silent 15 s
	if v := owner.stateOf(out); v.role != roleOwner || v.slot != 0 || v.reason != whyPeerLost {
		t.Fatalf("guest lost: %+v", v)
	}
	owner.state()
	g2 := h.open(addr(3, 1), 1)
	g2.enterID(id)
	h.tick(10 * time.Second)
	g2.state()
	out = h.tick(5 * time.Second)
	if v := g2.stateOf(out); v.role != roleNone || v.reason != whyPeerLost || len(h.s.rooms) != 0 {
		t.Fatalf("owner lost: %+v", v)
	}
	if h.tick(15 * time.Second); len(h.s.sessions) != 0 {
		t.Error("sessions left")
	}
}

func TestLimits(t *testing.T) {
	h := newHarness(t)
	var all []*client
	for i := range maxSessionsPerIP {
		all = append(all, h.open(addr(1, 100+i), 1))
	}
	h.now = h.now.Add(time.Second)
	want := packet(kindError, nonceOf(1), []byte{kindOpen, errYourAddress})
	if out := h.openRaw(addr(1, 99), nonceOf(1), 1); !bytes.Equal(out[0].p, want) {
		t.Errorf("17th session: %v", out)
	}
	for i := range maxRoomsPerIP {
		all[i].stateOf(all[i].host(0, "n"))
	}
	all[4].refused(all[4].host(0, "n"), kindHost, errYourAddress)

	guest := h.open(addr(2, 1), 1)
	guest.enterID(h.s.rooms[0].id)
	h.s.maxRooms = len(h.s.rooms)
	other := h.open(addr(3, 1), 1)
	other.refused(other.host(0, "n"), kindHost, errFull)
	h.s.maxRooms = 100

	// over the bandwidth limit: no new room, the match goes on
	h.s.maxKbps = 1
	h.log = nil
	for range 100 {
		guest.send(kindData, make([]byte, 100)...)
	}
	h.tick(time.Second)
	other.refused(other.host(0, "n"), kindHost, errFull)
	if out := guest.send(kindData, 1); len(out) != 1 || out[0].to != all[0].addr {
		t.Error("match cut by the bandwidth limit")
	}

	h.now = h.now.Add(10 * time.Second)
	n := 0
	for range 1000 {
		n += len(guest.send(kindData, 1))
	}
	if n != 240 {
		t.Errorf("%d packets passed in one instant, want 240", n)
	}
	h.now = h.now.Add(10 * time.Second)
	n = 0
	for range 240 {
		n += len(guest.send(kindData, make([]byte, maxData)...))
	}
	if n != 64<<10/maxPacket {
		t.Errorf("%d large packets passed, want %d", n, 64<<10/maxPacket)
	}
	n = 0
	for range 100 {
		n += len(other.send(kindPing))
	}
	if n > 20 {
		t.Errorf("%d pings answered in one instant", n)
	}

	for i := len(h.s.sessions); i < maxSessions; i++ {
		h.open(addr(1000+i, 1), 1)
	}
	want = packet(kindError, nonceOf(1), []byte{kindOpen, errFull})
	if out := h.openRaw(addr(9999, 1), nonceOf(1), 1); !bytes.Equal(out[0].p, want) {
		t.Errorf("session %d: %v", maxSessions+1, out)
	}
}

func TestHelloFlood(t *testing.T) {
	h := newHarness(t)
	p := packet(kindHello, nonceOf(1), make([]byte, 16))
	for i := range 100_000 {
		h.log = h.log[:0]
		h.s.handle(p, addr(i, 1000), h.now)
		h.now = h.now.Add(time.Millisecond)
	}
	if len(h.s.sessions) != 0 || len(h.s.rooms) != 0 {
		t.Fatalf("%d sessions after HELLOs", len(h.s.sessions))
	}
}

func TestRelayNoAlloc(t *testing.T) {
	h := newHarness(t)
	owner, guest := h.open(addr(1, 1), 1), h.open(addr(2, 1), 1)
	guest.enterID(owner.stateOf(owner.host(0, "n")).id)
	n := 0
	h.s.send = func([]byte, netip.AddrPort) { n++ }
	p := packet(kindData, owner.token, make([]byte, 100))
	if a := testing.AllocsPerRun(200, func() {
		copy(p[8:], owner.token)
		h.now = h.now.Add(10 * time.Millisecond)
		h.s.handle(p, owner.addr, h.now)
	}); a != 0 || n != 201 {
		t.Errorf("%v allocations, %d relayed", a, n)
	}
}
