package main

import (
	mrand "math/rand/v2"
	"net/netip"
	"sync/atomic"
	"testing"
	"time"
)

// nat is a home router: what it wrote to can answer it, the rest is dropped.
type nat struct {
	forward bool                                 // the port is open
	ipOnly  bool                                 // it remembers only the address it wrote to, not the port
	strict  bool                                 // another source port for each destination
	table   map[[2]netip.AddrPort]netip.AddrPort // {peer, outside} -> inside
	next    uint16
}

// lan is an address of the home network: it reaches the server without going through the router.
func lan(id byte) netip.AddrPort { return node4(192, 168, 7, id) }

func (n *nat) out(from, to netip.AddrPort) netip.AddrPort {
	if to.Addr().IsPrivate() {
		return from
	}
	if n.table == nil {
		n.table = map[[2]netip.AddrPort]netip.AddrPort{}
	}
	outside := from
	if n.strict {
		found := false
		for k, inside := range n.table {
			if k[0] == to && inside == from {
				outside, found = k[1], true
			}
		}
		if !found {
			n.next++
			outside = netip.AddrPortFrom(from.Addr(), 61000+n.next)
		}
	}
	n.table[[2]netip.AddrPort{to, outside}] = from
	return outside
}

func (n *nat) in(from, to netip.AddrPort) (netip.AddrPort, bool) {
	if from.Addr().IsPrivate() {
		return to, true
	}
	if inside, ok := n.table[[2]netip.AddrPort{from, to}]; ok {
		return inside, true
	}
	if n.ipOnly {
		for k, inside := range n.table {
			if k[0].Addr() == from.Addr() && k[1] == to {
				return inside, true
			}
		}
	}
	return to, n.forward
}

// home is a mesh of entries with one more server, at nth(9), behind a router.
func home(t *testing.T, entries int, router *nat) (w *network, h *server) {
	var list []netip.AddrPort
	for i := 1; i <= entries; i++ {
		list = append(list, nth(i))
	}
	w = newNetwork(t, list...)
	for _, a := range list {
		w.start(a)
	}
	w.run(10 * time.Second)
	if router != nil {
		w.nats = map[netip.Addr]*nat{nth(9).Addr(): router}
	}
	return w, w.start(nth(9))
}

func TestReach(t *testing.T) {
	for _, c := range []struct {
		name    string
		entries int
		router  *nat
		port    string
		punch   string
	}{
		{"no router", 3, nil, portOpen, "yes"},
		{"forwarded", 3, &nat{forward: true}, portOpen, "yes"},
		{"closed", 3, &nat{}, portClosed, "yes"},
		{"address only", 3, &nat{ipOnly: true}, portClosed, "yes"},
		{"strict", 3, &nat{strict: true}, portClosed, "no"},
		{"two entries", 2, &nat{}, portClosed, "yes"},
		{"one entry", 1, &nat{}, portUnknown, "unknown"},
		{"no entry but itself", 0, nil, portUnknown, "unknown"},
	} {
		t.Run(c.name, func(t *testing.T) {
			w, h := home(t, c.entries, c.router)
			w.run(20 * time.Second)
			if st := h.stats(w.now); st.port != c.port || st.punch != c.punch {
				t.Errorf("port %s, punch %s; want %s, %s", st.port, st.punch, c.port, c.punch)
			}
			if c.entries == 0 {
				return
			}
			if n := w.activeAt(nth(9)); n != c.entries {
				t.Error("neighbours:", n)
			}
			// a closed server: its rooms are listed, its address is not
			w.joinAt(lan(2), nth(9), 1, 1).host(0, "home")
			w.run(5 * time.Second)
			q := w.join(nth(1), 2, 1)
			if _, rooms, _ := q.list(); rooms["home"].Addr() != nth(9).Addr() {
				t.Error("ROOMS:", rooms)
			}
			addrs, _ := readServers(q.reply(kindServerList, q.ask(kindServers)))
			want := c.entries - 1
			if c.port != portClosed {
				want++
			}
			if len(addrs) != want {
				t.Error("SERVERLIST:", addrs)
			}
		})
	}
}

// TestReachAgain: after losing everyone it checks again, and what was written before lets nothing in.
// The address changed and the old neighbours are not gone yet: the check starts over.
func TestReachNewAddress(t *testing.T) {
	w, h := home(t, 3, &nat{})
	w.run(20 * time.Second)
	h.poke = make(chan struct{}, 1)
	nodes := h.mesh.active()
	if len(nodes) != 3 {
		t.Fatal(len(nodes), "neighbours")
	}
	for _, n := range nodes {
		n.seenAs = node4(45, 0, 9, 2)
	}
	h.reachTick(w.now)
	nodes[1].seenAs, nodes[2].seenAs = node4(45, 0, 10, 2), node4(45, 0, 10, 2)
	h.reachTick(w.now)
	if h.mesh.reach.port != "" || len(h.poke) != 1 || !nodes[0].seen.IsZero() || nodes[1].seen.IsZero() {
		t.Fatal(h.mesh.reach.port, len(h.poke), nodes[0].seen, nodes[1].seen)
	}
}

func TestReachAgain(t *testing.T) {
	router := &nat{}
	w, h := home(t, 3, router)
	w.run(20 * time.Second)
	cut := func(from, to netip.AddrPort) bool { return from.Addr() == nth(9).Addr() || to.Addr() == nth(9).Addr() }
	h.poke = make(chan struct{}, 1)
	w.cut = cut
	w.run(meshSilence + 5*time.Second)
	if st := h.stats(w.now); st.port != portUnknown || len(h.poke) != 1 {
		t.Fatal("still", st.port, len(h.poke))
	}
	w.cut = nil
	w.run(6 * time.Minute) // the dials had backed off
	if st := h.stats(w.now); st.port != portClosed || st.meshServers != 3 {
		t.Error(st.port, st.meshServers)
	}
	router.forward = true
	w.cut = cut
	w.run(meshSilence + 5*time.Second)
	w.cut = nil
	w.run(6 * time.Minute)
	if st := h.stats(w.now); st.port != portOpen {
		t.Error("after opening:", st.port)
	}
}

// TestReachLoss: losing one packet in five does not make an open server look closed.
func TestReachLoss(t *testing.T) {
	open := 0
	for seed := range uint64(20) {
		w, h := home(t, 5, &nat{forward: true})
		w.rng, w.loss = mrand.New(mrand.NewPCG(seed, 7)), 0.2
		w.run(40 * time.Second)
		switch h.stats(w.now).port {
		case portClosed:
			t.Error("seed", seed, "closed")
		case portOpen:
			open++
		}
	}
	t.Log(open, "of 20 open, the rest undecided")
}

func TestReachWhy(t *testing.T) {
	w, h := home(t, 3, &nat{})
	w.run(20 * time.Second)
	rs := h.router
	if rs != nil {
		t.Fatal("a router nobody asked")
	}
	for _, c := range []struct{ state, external, cgnat string }{
		{"none", "", "unknown"},
		{"mapped", nth(9).Addr().String(), "no"},
		{"refused", "0.0.0.0", "yes"},
		{"mapped", "100.64.0.2", "yes"},
		{"mapped", "192.168.1.2", "yes"},
		{"mapped", "20.9.9.9", "yes"}, // the neighbours see another one
		{"direct", "", "no"},
	} {
		now := routerState{state: c.state}
		if c.external != "" {
			now.external = netip.MustParseAddr(c.external)
		}
		h.router = new(atomic.Pointer[routerState])
		h.router.Store(&now)
		if st := h.stats(w.now); st.router != c.state || st.cgnat != c.cgnat {
			t.Error(c, "->", st.router, st.cgnat)
		}
		n := h.mesh.active()[0] // one of the three lies
		was := n.seenAs
		n.seenAs = netip.MustParseAddrPort("20.66.66.66:6666")
		if st := h.stats(w.now); st.cgnat != c.cgnat || st.punch != "yes" {
			t.Error(c, "with a liar ->", st.cgnat, st.punch)
		}
		n.seenAs = was
	}
}

// got is the body of the last packet of a type that reached an address, and forgets what arrived.
func (w *network) take(at netip.AddrPort, kind byte) (body []byte) {
	for _, p := range w.clients[at] {
		if p[5] == kind {
			body = p[headerLen:]
		}
	}
	return
}

// punch is what "For the game client" says: from the socket of its session at via, the player sends
// HELLO to the server h and MEET to via until h answers, then opens a session there. nil: it did not.
func punch(p *player, h netip.AddrPort, ticket, ref []byte) *player {
	w := p.w
	q := &player{w: w, addr: p.addr, server: h, token: nonceOf(200)}
	meet := append(append(appendAddr(nil, h), ticket...), ref...)
	for i := range 20 { // 10 s
		w.clients[p.addr] = nil
		if i%2 == 0 {
			w.post(packet(kindMeet, p.token, meet), p.addr, p.server, w.now)
		}
		w.post(packet(kindHello, q.token, make([]byte, 16)), p.addr, h, w.now)
		w.run(500 * time.Millisecond)
		cookie := w.take(p.addr, kindChallenge)
		if cookie == nil {
			continue
		}
		for range 10 {
			w.clients[p.addr] = nil
			w.post(packet(kindOpen, q.token, append(cookie, 1)), p.addr, h, w.now)
			w.run(500 * time.Millisecond)
			if token := w.take(p.addr, kindWelcome); token != nil {
				q.token = token
				return q
			}
		}
	}
	return nil
}

// until repeats a request until the answer comes, as a client does over a lossy path.
func (p *player) until(answer byte, kind byte, body ...byte) []byte {
	for range 20 {
		p.w.clients[p.addr] = nil
		p.w.post(packet(kind, p.token, body), p.addr, p.server, p.w.now)
		p.w.run(500 * time.Millisecond)
		if b := p.w.take(p.addr, answer); b != nil {
			return b
		}
	}
	p.w.Helper()
	p.w.Fatalf("no %#x for %#x", answer, kind)
	return nil
}

// data checks that both sides of a match hear each other.
func data(t *testing.T, a, b *player) {
	t.Helper()
	for i, pair := range [][2]*player{{a, b}, {b, a}} {
		want := []byte{'d', byte(i)}
		if got := pair[0].w.hear(pair[0], pair[1], want); string(got) != string(want) {
			t.Error("DATA", i, got)
		}
	}
}

func (w *network) hear(from, to *player, sent []byte) []byte {
	for range 20 {
		w.clients[to.addr] = nil
		w.post(packet(kindData, from.token, sent), from.addr, from.server, w.now)
		w.run(200 * time.Millisecond)
		if b := w.take(to.addr, kindData); b != nil {
			return b
		}
	}
	return nil
}

// closedHome is a closed server with a room hosted from its own network, and a player behind
// another router with a session at an entry.
func closedHome(t *testing.T, router, players *nat, loss float64) (w *network, h *server, owner, p *player, room view) {
	w, h = home(t, 3, router)
	w.run(20 * time.Second)
	owner = w.joinAt(lan(2), nth(9), 1, 1)
	room = owner.host(0, "home")
	w.run(5 * time.Second)
	p = w.join(nth(1), 2, 1)
	if players != nil {
		w.nats[p.addr.Addr()] = players
		p = w.joinAt(p.addr, nth(1), 3, 1)
	}
	w.loss = loss
	return
}

func byID(id [8]byte) []byte { return append([]byte{0}, id[:]...) }

func TestPunch(t *testing.T) {
	for _, loss := range []float64{0, 0.2} {
		w, h, owner, p, room := closedHome(t, &nat{}, &nat{}, loss)
		if st := h.stats(w.now); st.port != portClosed {
			t.Fatal(st.port)
		}
		q := punch(p, nth(9), make([]byte, ticketLen), byID(room.id))
		if q == nil {
			t.Fatal("loss", loss, ": no way in")
		}
		if st := q.until(kindState, kindEnter, byID(room.id)...); st[2] != roleGuest {
			t.Fatal("not a guest", st)
		}
		data(t, owner, q)
	}
	// without MEET there is no way in
	w, _, _, p, _ := closedHome(t, &nat{}, &nat{}, 0)
	w.clients[p.addr] = nil
	w.post(packet(kindHello, nonceOf(5), make([]byte, 16)), p.addr, nth(9), w.now)
	w.run(time.Second)
	if w.take(p.addr, kindChallenge) != nil {
		t.Error("a closed server answered")
	}
}

func meetBody(h netip.AddrPort, ticket, ref []byte) []byte {
	return append(append(appendAddr(nil, h), ticket...), ref...)
}

// TestMoveRoom: where punching fails, the room of a closed server goes to the player's entry.
func TestMoveRoom(t *testing.T) {
	ticket := []byte("ticket01")
	for _, opts := range []byte{0, optPrivate} {
		for _, loss := range []float64{0, 0.2} {
			// the player's router takes another port for the server, so the knock does not let its HELLO in
			w, _, owner, p, room := closedHome(t, &nat{}, &nat{strict: true}, 0)
			ref := byID(room.id)
			if opts == optPrivate {
				owner.ask(kindLeave, room.id[:]...)
				room = owner.host(opts, "private")
				ref = append([]byte{1}, room.code...)
				w.run(5 * time.Second)
			}
			w.loss = loss
			if punch(p, nth(9), make([]byte, ticketLen), ref) != nil {
				t.Fatal("punched through")
			}
			var moved []byte
			for range 20 {
				w.clients[owner.addr] = nil
				w.post(packet(kindMeet, p.token, meetBody(nth(9), ticket, ref)), p.addr, p.server, w.now)
				w.run(time.Second)
				if moved = w.take(owner.addr, kindMoved); moved != nil {
					break
				}
			}
			if len(moved) != movedOwnerLen || readAddr(moved) != nth(1) || string(moved[addrLen:]) != string(ticket) {
				t.Fatalf("opts %d, loss %v: MOVED %x", opts, loss, moved)
			}
			w.loss = 0 // the owner's own path is at home
			there := w.joinAt(lan(2), nth(1), 4, 1)
			w.loss = loss
			body := append(append([]byte{opts | optID}, ticket...), "moved"...)
			if st := there.until(kindState, kindHost, body...); st[2] != roleOwner || string(st[6:14]) != string(ticket) {
				t.Fatal("HOST with the ticket", st)
			}
			owner.ask(kindLeave, room.id[:]...)
			if st := p.until(kindState, kindEnter, byID([8]byte(ticket))...); st[2] != roleGuest {
				t.Fatal("not a guest", st)
			}
			data(t, there, p)
		}
	}
}

// TestMoveRefused: an open server keeps its rooms, and only an entry can receive one.
func TestMoveRefused(t *testing.T) {
	ticket := []byte("ticket01")
	w, h, owner, p, room := closedHome(t, &nat{forward: true}, nil, 0)
	w.clients[owner.addr] = nil
	p.ask(kindMeet, meetBody(nth(9), ticket, byID(room.id))...)
	w.run(time.Second)
	if st := h.stats(w.now); st.port != portOpen || w.take(owner.addr, kindMoved) != nil {
		t.Error("an open server moved a room:", st.port)
	}

	w, h, owner, p, room = closedHome(t, &nat{}, nil, 0)
	w.start(nth(8)) // not in the list
	w.run(3 * time.Minute)
	if n := h.mesh.node(nth(8)); n == nil || !n.active {
		t.Fatal("the server outside the list is no neighbour")
	}
	owner.ask(kindPing)
	q := w.join(nth(8), 5, 1)
	w.clients[owner.addr], w.clients[q.addr] = nil, nil
	q.ask(kindMeet, meetBody(nth(9), ticket, byID(room.id))...)
	w.run(time.Second)
	if w.take(q.addr, kindKnock) == nil && w.sentTo(q.addr, kindKnock) == 0 {
		t.Error("no knock")
	}
	if w.take(owner.addr, kindMoved) != nil {
		t.Error("a room moved to a server outside the list")
	}
}

func TestMeetRefusals(t *testing.T) {
	w, h, owner, p, room := closedHome(t, &nat{}, nil, 0)
	knocks := func(ref []byte) int {
		t.Helper()
		w.run(time.Second)
		before := w.sentTo(p.addr, kindKnock)
		p.ask(kindMeet, meetBody(nth(9), make([]byte, ticketLen), ref)...)
		w.run(time.Second)
		return w.sentTo(p.addr, kindKnock) - before
	}
	code := append([]byte{1}, room.code...)
	if knocks(byID(room.id)) != 1 || knocks(code) != 1 {
		t.Fatal("no knock for the room")
	}
	if e := p.reply(kindError, p.ask(kindMeet, meetBody(nth(7), make([]byte, ticketLen), code)...)); e[0] != kindMeet || e[1] != errNoRoom {
		t.Error("unknown server:", e)
	}
	if knocks(byID([8]byte{1})) != 0 {
		t.Error("knocked for no room")
	}
	wrong := []byte("\x01" + room.code[:prefixLen] + "AAAAAA")
	for range 5 {
		if knocks(wrong) != 0 {
			t.Error("knocked for a wrong code")
		}
	}
	// five wrong codes: silence even for the right one, for a while
	for range 8 {
		p.ask(kindMeet, meetBody(nth(9), make([]byte, ticketLen), wrong)...)
	}
	before := w.sentTo(p.addr, kindKnock)
	p.ask(kindMeet, meetBody(nth(9), make([]byte, ticketLen), code)...)
	if w.sentTo(p.addr, kindKnock) != before {
		t.Error("a right code after too many wrong ones")
	}
	w.run(5 * time.Second)
	if knocks(code) != 1 {
		t.Error("still silent")
	}
	// private by id, with a guest, banned
	owner.ask(kindLeave, room.id[:]...)
	private := owner.host(optPrivate, "secret")
	if knocks(byID(private.id)) != 0 || knocks(append([]byte{1}, private.code...)) != 1 {
		t.Error("a private room is reached by code only")
	}
	guest := w.joinAt(lan(3), nth(9), 7, 1)
	st := readState(packet(kindState, guest.token, guest.reply(kindState, guest.ask(kindEnter, append([]byte{1}, private.code...)...))))
	if st.role != roleGuest || knocks(append([]byte{1}, private.code...)) != 0 {
		t.Error("knocked for a full room", st.role)
	}
	owner.ask(kindKick, 1, 0)
	h.rooms[0].banned[p.addr.Addr()] = w.now.Add(time.Hour)
	if knocks(append([]byte{1}, private.code...)) != 0 {
		t.Error("knocked for a banned player")
	}
	// an id in use
	ticket := []byte("ticket01")
	for i, id := range [][]byte{ticket, ticket, make([]byte, ticketLen)} {
		c := w.join(nth(1), 20+i, 1)
		body := append(append([]byte{optID}, id...), 'x')
		out := c.ask(kindHost, body...)
		if i == 0 {
			c.reply(kindState, out)
		} else if e := c.reply(kindError, out); e[1] != errBusy {
			t.Error("id", i, e)
		}
	}
}

// knocksSince counts the KNOCKs sent after the first n datagrams, and fails on one to a bad address.
func (w *network) knocksSince(t *testing.T, n int) (knocks int) {
	t.Helper()
	for _, m := range w.log[n:] {
		if m.p[5] == kindKnock {
			knocks++
			if !allowed(m.to, false) {
				t.Error("KNOCK to", m.to)
			}
		}
	}
	return
}

// TestReachMalicious: what a hostile neighbour can do with CHECK and INTRO.
func TestReachMalicious(t *testing.T) {
	w := newNetwork(t, nth(1))
	w.start(nth(1))
	w.start(nth(2))
	w.run(5 * time.Second)
	owner, guest := w.join(nth(2), 4, 1), w.join(nth(2), 5, 1)
	room := owner.host(0, "match")
	guest.ask(kindEnter, byID(room.id)...)
	other := w.join(nth(2), 6, 1)
	waiting := other.host(0, "waiting")
	e, ok := w.dialEvil(node4(40, 0, 0, 1), nth(2), 9)
	if !ok {
		t.Fatal("no handshake")
	}
	e.announce()
	s := w.servers[nth(2)]
	nonce := make([]byte, len(s.mesh.reach.nonce))
	ticket := []byte("ticket01")
	send := func(kind byte, list []byte) int {
		n := len(w.log)
		e.send(e.signed(kind, list))
		return w.knocksSince(t, n)
	}
	knockAt := func(a netip.AddrPort) []byte { return append(appendAddr([]byte{checkKnock}, a), nonce...) }
	intro := func(a netip.AddrPort, ref []byte) []byte {
		return append(append(appendAddr(nil, a), ticket...), ref...)
	}
	victim := node4(50, 0, 0, 1)

	before := s.drops.auth
	for kind, list := range map[byte][]byte{kindCheck: knockAt(victim), kindIntro: intro(victim, byID(waiting.id))} {
		p := e.signed(kind, list)
		p[len(p)-1] ^= 1
		n := len(w.log)
		e.send(p)
		if w.knocksSince(t, n) != 0 {
			t.Error("wrong signature obeyed", kind)
		}
	}
	if s.drops.auth != before+2 {
		t.Error("auth drops", s.drops.auth-before)
	}
	for _, a := range []netip.AddrPort{netip.MustParseAddrPort("10.0.0.1:47310"), netip.MustParseAddrPort("127.0.0.1:47310"),
		netip.MustParseAddrPort("20.0.0.9:53")} {
		if send(kindCheck, knockAt(a))+send(kindIntro, intro(a, byID(waiting.id))) != 0 {
			t.Error("knocked at", a)
		}
	}
	for _, kind := range []byte{kindCheck, kindIntro} {
		w.run(2 * time.Second)
		e.announce()
		knocks := 0
		for i := range 64 {
			a := node4(50, 0, 1, byte(i))
			if kind == kindCheck {
				knocks += send(kind, knockAt(a))
			} else {
				knocks += send(kind, intro(a, byID(waiting.id)))
			}
		}
		if knocks == 0 || knocks > 5 {
			t.Error(kind, ": 64 victims,", knocks, "knocks")
		}
	}
	w.run(2 * time.Second)
	e.announce()
	if send(kindIntro, intro(victim, byID([8]byte{9}))) != 0 {
		t.Error("knocked for no room")
	}
	w.clients[other.addr] = nil
	if send(kindIntro, intro(victim, byID(waiting.id))) != 1 || w.take(other.addr, kindMoved) != nil {
		t.Error("a ticket from outside the entries moved a room")
	}
	w.clients[owner.addr] = nil
	guest.ask(kindData, 'x')
	if string(w.got(owner.addr, kindData)) != "x" {
		t.Error("the match stopped")
	}
	check(t, s)
}

// TestReachSilentVia: a neighbour that does not pass the CHECK on makes an open server look closed.
// It is a known limit: it changes a log line and lets rooms move to a server of the list.
func TestReachSilentVia(t *testing.T) {
	w := newNetwork(t)
	w.start(nth(1))
	e, ok := w.dialEvil(node4(40, 0, 0, 1), nth(1), 9)
	if !ok {
		t.Fatal("no handshake")
	}
	e.announce()
	e.peers(node4(40, 0, 0, 2))
	w.run(30*time.Second, e.alive())
	if st := w.servers[nth(1)].stats(w.now); st.port != portClosed {
		t.Error(st.port)
	}
}

func TestKnock(t *testing.T) {
	a := nth(2)
	s := newServer(2, 16000, func([]byte, netip.AddrPort) { t.Error("a KNOCK was answered") })
	s.mesh = newMesh(keyAt(nth(1)))
	r := &s.mesh.reach
	r.candidates, r.nonce = []netip.AddrPort{a}, [16]byte{1}
	s.knocked(r.nonce[:], a) // nothing asked, or too late
	r.asked = time.Unix(1, 0)
	s.knocked(make([]byte, 16), a)
	s.knocked(r.nonce[:], nth(3))
	s.handle(packet(kindKnock, make([]byte, 16), nil), a, time.Unix(1, 0))
	if r.port != "" {
		t.Fatal("opened by a wrong KNOCK:", r.port)
	}
	s.knocked(r.nonce[:], a)
	if r.port != portOpen {
		t.Fatal(r.port)
	}
}
