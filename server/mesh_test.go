package main

import (
	"bytes"
	"crypto/ed25519"
	"crypto/sha256"
	"encoding/binary"
	"fmt"
	mrand "math/rand/v2"
	"net/netip"
	"os"
	"os/exec"
	"path/filepath"
	"slices"
	"strings"
	"syscall"
	"testing"
	"time"
)

// network is a mesh with no socket: invented internet addresses, a queue of packets with delay, loss
// and cuts, and a clock that only moves when told. Every send is recorded.
type network struct {
	*testing.T
	now     time.Time
	servers map[netip.AddrPort]*server
	order   []netip.AddrPort
	list    netList
	queue   []datagram
	log     []datagram // every send
	loss    float64
	delay   time.Duration
	cut     func(from, to netip.AddrPort) bool
	clients map[netip.AddrPort][][]byte // what arrived at whoever is not a server
	rng     *mrand.Rand
	nats    map[netip.Addr]*nat // who is behind a router, by address

	unapproved map[netip.AddrPort]bool   // servers whose key is not on the list
	versions   map[netip.AddrPort]uint16 // mesh version, when not this code's
}

type datagram struct {
	p        []byte
	from, to netip.AddrPort
	at       time.Time
}

const step = 100 * time.Millisecond

func node4(a, b, c, d byte) netip.AddrPort {
	return netip.AddrPortFrom(netip.AddrFrom4([4]byte{a, b, c, d}), 47310)
}

// nth is the address of the nth server of a test.
func nth(i int) netip.AddrPort { return node4(20, 0, byte(i), 1) }

func newNetwork(t *testing.T, entries ...netip.AddrPort) *network {
	return &network{T: t, now: time.Unix(1_800_000_000, 0), servers: map[netip.AddrPort]*server{},
		list: netList{entries: entries, keys: map[[32]byte]bool{}}, clients: map[netip.AddrPort][][]byte{}, rng: mrand.New(mrand.NewPCG(1, 2))}
}

// keyAt is the kept key of the server at an address: a restart has the same one.
func keyAt(a netip.AddrPort) ed25519.PrivateKey {
	seed := sha256.Sum256([]byte(a.String()))
	return ed25519.NewKeyFromSeed(seed[:])
}

func (w *network) approve(k ed25519.PrivateKey) {
	w.list.keys[[32]byte(k.Public().(ed25519.PublicKey))] = true
}

// start runs a server at an address; starting again there is a restart.
func (w *network) start(a netip.AddrPort) *server {
	var s *server
	from := func(port netip.AddrPort) func([]byte, netip.AddrPort) {
		return func(p []byte, to netip.AddrPort) {
			if w.servers[a] != s {
				return
			}
			w.log = append(w.log, w.post(p, port, to, w.now.Add(w.delay)))
		}
	}
	s = newServer(500, 100_000, from(a))
	s.knock = from(netip.AddrPortFrom(a.Addr(), 50000)) // another socket
	s.port = a.Port()
	if !w.unapproved[a] {
		w.approve(keyAt(a))
	}
	s.mesh = newMesh(keyAt(a))
	if v, ok := w.versions[a]; ok {
		s.mesh.version = v
	}
	s.mesh.updates <- w.list
	if _, ok := w.servers[a]; !ok {
		w.order = append(w.order, a)
	}
	w.servers[a] = s
	s.tick(w.now)
	w.deliver()
	return s
}

// post puts a datagram on the way, through the sender's router.
func (w *network) post(p []byte, from, to netip.AddrPort, at time.Time) datagram {
	if n := w.nats[from.Addr()]; n != nil {
		from = n.out(from, to)
	}
	m := datagram{bytes.Clone(p), from, to, at}
	w.queue = append(w.queue, m)
	return m
}

func (w *network) stop(a netip.AddrPort) {
	delete(w.servers, a)
	w.order = slices.DeleteFunc(w.order, func(x netip.AddrPort) bool { return x == a })
}

func (w *network) deliver() {
	for i := 0; i < len(w.queue); i++ {
		m := w.queue[i]
		if m.at.After(w.now) {
			continue
		}
		w.queue = slices.Delete(w.queue, i, i+1)
		i--
		if w.cut != nil && w.cut(m.from, m.to) || w.loss > 0 && w.rng.Float64() < w.loss {
			continue
		}
		to := m.to
		if n := w.nats[to.Addr()]; n != nil {
			var ok bool
			if to, ok = n.in(m.from, to); !ok {
				continue
			}
		}
		if s := w.servers[to]; s != nil {
			s.handle(bytes.Clone(m.p), m.from, w.now)
		} else {
			w.clients[to] = append(w.clients[to], m.p)
		}
	}
}

func (w *network) alive() {
	for _, s := range w.servers {
		for _, c := range s.sessions {
			c.seen = w.now
		}
	}
}

// run moves the clock; each server ticks once a second. The players never go silent.
func (w *network) run(d time.Duration, each ...func()) {
	for range int(d / step) {
		w.now = w.now.Add(step)
		w.alive()
		if w.now.UnixMilli()%1000 == 0 {
			for _, a := range w.order {
				w.servers[a].tick(w.now)
				w.deliver()
			}
		}
		w.deliver()
		for _, f := range each {
			f()
		}
	}
}

// player is a client of one server.
type player struct {
	w            *network
	addr, server netip.AddrPort
	token        []byte
}

// ask sends one packet and returns what came back.
func (p *player) ask(kind byte, body ...byte) [][]byte {
	p.w.clients[p.addr] = nil
	p.w.post(packet(kind, p.token, body), p.addr, p.server, p.w.now)
	p.w.run(2*p.w.delay + step)
	return p.w.clients[p.addr]
}

func (w *network) join(server netip.AddrPort, id int, edition byte) *player {
	return w.joinAt(node4(30, 0, byte(id), 1), server, id, edition)
}

func (w *network) joinAt(addr, server netip.AddrPort, id int, edition byte) *player {
	p := &player{w: w, addr: addr, server: server, token: nonceOf(byte(id))}
	for _, m := range p.ask(kindHello, make([]byte, 16)...) {
		if m[5] != kindChallenge {
			continue
		}
		for _, r := range p.ask(kindOpen, append(bytes.Clone(m[headerLen:]), edition)...) {
			if r[5] == kindWelcome {
				p.token = r[headerLen:]
				return p
			}
		}
	}
	w.Fatalf("no session on %v", server)
	return nil
}

// reply is the first packet of a type among what came back.
func (p *player) reply(kind byte, out [][]byte) []byte {
	p.w.Helper()
	for _, m := range out {
		if m[5] == kind {
			return m[headerLen:]
		}
	}
	p.w.Fatalf("no %#x in %x", kind, out)
	return nil
}

func (p *player) host(opts byte, notice string) view {
	p.w.Helper()
	for _, m := range p.ask(kindHost, append([]byte{opts}, notice...)...) {
		if m[5] == kindState {
			return readState(m)
		}
	}
	p.w.Fatalf("no STATE for HOST %q", notice)
	return view{}
}

// list is the first page: total and notice -> server.
func (p *player) list() (int, map[string]netip.AddrPort, []listing) {
	p.w.Helper()
	p.w.run(time.Second) // LIST costs 5
	b := p.reply(kindRooms, p.ask(kindList, 0))
	rooms := map[string]netip.AddrPort{}
	var all []listing
	for i, n := 4, int(b[3]); n > 0; n-- {
		r := listing{id: [8]byte(b[i:]), notice: b[i+15 : i+15+int(b[i+14])]}
		if a := readAddr(b[i+8:]); a.Port() != 0 {
			r.addr = a
		}
		i += 15 + len(r.notice)
		if _, ok := rooms[string(r.notice)]; ok {
			p.w.Errorf("%q listed twice", r.notice)
		}
		rooms[string(r.notice)] = r.addr
		all = append(all, r)
	}
	return int(b[1]) | int(b[2])<<8, rooms, all
}

// sees checks a player's list: these notices and no others, each at its server.
func (p *player) sees(want map[string]netip.AddrPort) {
	p.w.Helper()
	_, got, _ := p.list()
	for notice, a := range want {
		if a == p.server {
			a = netip.AddrPort{} // its own rooms have no address
		}
		if g, ok := got[notice]; !ok || g != a {
			p.w.Errorf("player on %v: room %q: %v %v, want %v", p.server, notice, g, ok, a)
		}
	}
	if len(got) != len(want) {
		p.w.Errorf("player on %v sees %v, want %v", p.server, got, want)
	}
}

// triangle is three servers that only know the first one.
func triangle(t *testing.T) (w *network, p [3]*player) {
	w = newNetwork(t, nth(1))
	for i := 1; i <= 3; i++ {
		w.start(nth(i))
	}
	for i := range p {
		p[i] = w.join(nth(i+1), i+1, 1)
	}
	return
}

func names(p [3]*player) map[string]netip.AddrPort {
	return map[string]netip.AddrPort{"one": p[0].server, "two": p[1].server, "three": p[2].server}
}

func hostAll(p [3]*player) {
	for i, n := range []string{"one", "two", "three"} {
		p[i].host(0, n)
	}
}

func (w *network) activeAt(a netip.AddrPort) int { return len(w.servers[a].mesh.active()) }

func TestMeshThreeServers(t *testing.T) {
	w, p := triangle(t)
	hostAll(p)
	w.run(15 * time.Second)
	if st := w.servers[nth(1)].stats(w.now); st.meshServers != 2 || st.meshRooms != 2 {
		t.Error("counts of the mesh:", st.meshServers, st.meshRooms)
	}
	// a private room, a full one and another edition's: never listed
	owner, hidden, other := w.join(nth(2), 4, 1), w.join(nth(2), 5, 1), w.join(nth(3), 6, 2)
	full := owner.host(0, "full")
	w.join(nth(2), 7, 1).ask(kindEnter, append([]byte{0}, full.id[:]...)...)
	hidden.host(optPrivate, "private")
	other.host(0, "bs")
	w.run(15 * time.Second)
	for i := range p {
		p[i].sees(names(p))
	}
	w.join(nth(1), 8, 2).sees(map[string]netip.AddrPort{"bs": nth(3)})
	for i := 1; i <= 3; i++ {
		b := p[0].reply(kindServerList, w.join(nth(i), 10+i, 1).ask(kindServers))
		addrs, ok := readServers(b)
		if !ok || len(addrs) != 2 || slices.Contains(addrs, nth(i)) {
			t.Errorf("SERVERLIST of %d: %v", i, addrs)
		}
	}
}

func TestMeshEnterElsewhere(t *testing.T) {
	w, p := triangle(t)
	a, b := p[1], p[2]
	room := a.host(0, "room")
	private := w.join(nth(2), 4, 1).host(optPrivate, "secret")
	if len(private.code) != prefixLen+codeLen || private.code[:prefixLen] != w.servers[nth(2)].mesh.prefix {
		t.Fatal("code", private.code)
	}
	w.run(10 * time.Second)
	// by the address in ROOMS: a session there, then ENTER
	_, rooms, all := b.list()
	g := w.join(rooms["room"], 5, 1)
	if st := readState(packet(kindState, g.token, g.reply(kindState, g.ask(kindEnter, append([]byte{0}, all[0].id[:]...)...)))); st.role != roleGuest || st.id != room.id {
		t.Fatal(st)
	}
	g.w.clients[a.addr] = nil
	g.ask(kindData, 'h', 'i')
	if got := a.reply(kindData, w.clients[a.addr]); string(got) != "hi" {
		t.Fatal("DATA", got)
	}
	// by code, asked at another server: MOVED, and no wrong code spent
	visitor := w.join(nth(1), 6, 1)
	enter := append([]byte{1}, private.code...)
	for range 8 {
		w.run(time.Second)
		if to := readAddr(visitor.reply(kindMoved, visitor.ask(kindEnter, enter...))); to != nth(2) {
			t.Fatal("MOVED to", to)
		}
	}
	there := w.join(nth(2), 7, 1)
	if st := there.reply(kindState, there.ask(kindEnter, enter...)); st[2] != roleGuest {
		t.Fatal("not a guest", st)
	}
	// an unknown start is a wrong code; in a room, that comes first
	unknown := []byte("\x01" + "AAAAAAAAAA")
	if e := visitor.reply(kindError, visitor.ask(kindEnter, unknown...)); e[1] != errNoRoom {
		t.Error(e)
	}
	if e := g.reply(kindError, g.ask(kindEnter, enter...)); e[1] != errInRoom {
		t.Error(e)
	}
}

func TestMeshNewAndGone(t *testing.T) {
	w, p := triangle(t)
	hostAll(p)
	w.run(15 * time.Second)
	// a new server, with the mesh up
	w.start(nth(4))
	late := w.join(nth(4), 4, 1)
	late.host(0, "four")
	all := names(p)
	all["four"] = nth(4)
	w.run(15 * time.Second)
	for _, q := range append(p[:], late) {
		q.sees(all)
	}
	// one falls
	w.stop(nth(4))
	delete(all, "four")
	w.run(12 * time.Second)
	for _, q := range p {
		q.sees(all)
	}
	w.run(20 * time.Second) // the server itself lasts longer than its rooms
	if n := w.activeAt(nth(1)); n != 2 {
		t.Error("neighbours of the entry:", n)
	}
	// the entry falls: the others still see each other
	w.stop(nth(1))
	delete(all, "one")
	w.run(12 * time.Second)
	p[1].sees(all)
	p[2].sees(all)
	// and comes back: a new key, accepted again (the dial backs off up to 5 min)
	w.run(6 * time.Minute)
	w.start(nth(1))
	w.join(nth(1), 5, 1).host(0, "one")
	all["one"] = nth(1)
	w.run(maxRetry + 15*time.Second)
	p[1].sees(all)
	p[2].sees(all)
	// a server that changes address
	w.stop(nth(3))
	w.start(nth(9))
	w.join(nth(9), 6, 1).host(0, "nine")
	delete(all, "three")
	all["nine"] = nth(9)
	w.run(15 * time.Second)
	p[1].sees(all)
}

// With 20% loss no server leaves the mesh.
func TestMeshLoss(t *testing.T) {
	w, p := triangle(t)
	hostAll(p)
	w.run(15 * time.Second)
	w.loss, w.delay = 0.2, 200*time.Millisecond
	gone, missing := 0, map[[2]netip.AddrPort]int{}
	longest := 0
	w.run(10*time.Minute, func() {
		for _, a := range w.order {
			for _, b := range w.order {
				if a == b {
					continue
				}
				k := [2]netip.AddrPort{a, b}
				if n := w.servers[a].mesh.node(b); n != nil && n.active {
					missing[k] = 0
					continue
				}
				if missing[k] == 0 {
					gone++
				}
				missing[k]++
				longest = max(longest, missing[k])
			}
		}
	})
	w.loss, w.delay = 0, 0
	w.run(time.Minute)
	for i := range p {
		p[i].sees(names(p))
	}
	if away := time.Duration(longest) * step; away > time.Minute {
		t.Error("a server was away for", away)
	}
	if gone > 0 {
		// rooms expire sooner (10 s) and may flicker; membership (30 s) must not.
		t.Errorf("a server left another's mesh %d times in 10 min (longest %v away)", gone, time.Duration(longest)*step)
	}
}

func TestMeshCrossedDial(t *testing.T) {
	w := newNetwork(t, nth(1), nth(2))
	w.delay = 200 * time.Millisecond // both HELLOs are on the way before any arrives
	w.start(nth(1))
	w.start(nth(2))
	w.run(5 * time.Second)
	if w.activeAt(nth(1)) != 1 || w.activeAt(nth(2)) != 1 {
		t.Fatal(w.activeAt(nth(1)), w.activeAt(nth(2)))
	}
}

func (w *network) sentTo(to netip.AddrPort, kind byte) (n int) {
	for _, m := range w.log {
		if m.to == to && m.p[5] == kind {
			n++
		}
	}
	return
}

func TestMeshSelf(t *testing.T) {
	w := newNetwork(t, nth(1))
	w.start(nth(1))
	w.run(20 * time.Minute)
	m := w.servers[nth(1)].mesh
	if len(m.nodes) != 0 || w.sentTo(nth(1), kindHello) != 1 {
		t.Fatal(len(m.nodes), w.sentTo(nth(1), kindHello))
	}
	m.updates <- w.list // the next read of the list asks once more
	w.run(20 * time.Minute)
	if len(m.nodes) != 0 || w.sentTo(nth(1), kindHello) != 2 {
		t.Fatal(len(m.nodes), w.sentTo(nth(1), kindHello))
	}
}

func TestMeshBlocked(t *testing.T) {
	w, p := triangle(t)
	hostAll(p)
	w.run(10 * time.Second)
	l := w.list
	l.blocked = prefixes("20.0.3.0/24")
	w.servers[nth(1)].mesh.updates <- l
	w.run(time.Second)
	if w.activeAt(nth(1)) != 1 {
		t.Fatal("not cut at once", w.activeAt(nth(1)))
	}
	from := len(w.log)
	w.run(10 * time.Minute)
	for _, m := range w.log[from:] {
		if m.from == nth(1) && m.to == nth(3) && m.p[5] != kindChallenge { // its HELLO is still answered
			t.Fatalf("sent %#x to a blocked server", m.p[5])
		}
	}
	if w.activeAt(nth(1)) != 1 || w.servers[nth(1)].mesh.node(nth(3)) != nil {
		t.Fatal("came back")
	}
}

// evil is a server we drive by hand: its own key and a proper handshake.
type evil struct {
	w          *network
	addr, mark netip.AddrPort // mark: the honest server it talks to
	priv       ed25519.PrivateKey
	pub, to    []byte // its key and the honest server's
	nonce      []byte
	number     uint32
}

func (e *evil) send(p []byte) {
	e.w.queue = append(e.w.queue, datagram{p, e.addr, e.mark, e.w.now})
	e.w.deliver()
}

func (w *network) got(at netip.AddrPort, kind byte) []byte {
	for _, p := range w.clients[at] {
		if p[5] == kind {
			return p[headerLen:]
		}
	}
	return nil
}

// dialEvil does HELLO, PEER. It returns false when the server does not answer.
func (w *network) dialEvil(addr, mark netip.AddrPort, seed byte) (*evil, bool) {
	priv := ed25519.NewKeyFromSeed(bytes.Repeat([]byte{seed}, 32))
	e := &evil{w: w, addr: addr, mark: mark, priv: priv, pub: priv.Public().(ed25519.PublicKey), nonce: nonceOf(seed)}
	w.approve(priv)
	w.clients[addr] = nil
	e.send(packet(kindHello, e.nonce, make([]byte, 16)))
	cookie := w.got(addr, kindChallenge)
	if cookie == nil {
		return e, false
	}
	e.send(peerPacket(e.nonce, cookie, e.priv, meshVersion))
	ok := w.got(addr, kindPeerOK)
	if ok == nil {
		return e, false
	}
	e.to = bytes.Clone(ok[:ed25519.PublicKeySize])
	return e, true
}

func (e *evil) signed(kind byte, list []byte) []byte {
	e.number++
	return signedPacket(kind, e.nonce, e.number, list, e.priv, e.to)
}

func (e *evil) announce(rooms ...remote) { e.send(e.signed(kindAnnounce, announceList(false, rooms))) }
func (e *evil) peers(a ...netip.AddrPort) {
	e.send(e.signed(kindPeers, serverList(a)))
}

// sign of life once a second, so it stays listed while the clock runs.
func (e *evil) alive() func() {
	return func() {
		if e.w.now.UnixMilli()%1000 == 0 {
			e.announce()
		}
	}
}

func TestMeshReflection(t *testing.T) {
	w := newNetwork(t)
	w.start(nth(1))
	e, ok := w.dialEvil(node4(40, 0, 0, 1), nth(1), 9)
	if !ok {
		t.Fatal("no handshake")
	}
	e.announce()
	var victims []netip.AddrPort
	for i := range maxServers {
		victims = append(victims, node4(50, 0, 0, byte(i+1)))
	}
	var bad []netip.AddrPort
	for _, ip := range []string{"10.0.0.1", "192.168.1.1", "127.0.0.1", "169.254.0.1", "224.0.0.1", "100.64.0.1", "240.0.0.1", "0.0.0.1", "203.0.113.9"} {
		bad = append(bad, netip.AddrPortFrom(netip.MustParseAddr(ip), 47310))
	}
	bad = append(bad, netip.MustParseAddrPort("8.8.8.8:53"), netip.MustParseAddrPort("8.8.4.4:1023"))
	start := len(w.log)
	for range 60 { // half an hour of asking again
		e.peers(victims...)
		w.run(30*time.Second, e.alive())
		e.peers(append(bad, victims[:40]...)...)
		w.run(30*time.Second, e.alive())
	}
	hellos, perTick := map[netip.AddrPort]int{}, map[time.Time]int{}
	for _, m := range w.log[start:] {
		if slices.Contains(bad, m.to) {
			t.Fatal("sent to", m.to)
		}
		if m.to == e.addr {
			continue
		}
		if m.p[5] != kindHello || len(m.p) != 40 {
			t.Fatalf("%x to a victim", m.p)
		}
		hellos[m.to]++
		perTick[m.at]++
	}
	for _, v := range victims {
		if hellos[v] != learnedTries {
			t.Errorf("%v got %d HELLOs", v, hellos[v])
		}
	}
	for at, n := range perTick {
		if n > 5 {
			t.Error(n, "HELLOs at", at)
		}
	}
}

func TestMeshMalicious(t *testing.T) {
	w := newNetwork(t, nth(1))
	for i := 1; i <= 3; i++ {
		w.start(nth(i))
	}
	w.run(5 * time.Second)
	one, three := w.join(nth(1), 1, 1), w.join(nth(3), 3, 1)
	owner, guest := w.join(nth(2), 4, 1), w.join(nth(2), 5, 1)
	oneID := one.host(0, "one").id
	three.host(0, "three")
	playing := owner.host(0, "match")
	guest.ask(kindEnter, append([]byte{0}, playing.id[:]...)...)
	viewer := w.join(nth(2), 6, 1)
	w.run(10 * time.Second)

	// the honest rooms are on the first page and the match runs; nobody's state is broken
	intact := func(name string) {
		t.Helper()
		_, rooms, _ := viewer.list()
		for notice, a := range map[string]netip.AddrPort{"one": nth(1), "three": nth(3)} {
			if rooms[notice] != a {
				t.Errorf("%s: %q: %v in %v", name, notice, rooms[notice], rooms)
			}
		}
		w.clients[owner.addr] = nil
		guest.ask(kindData, 'x')
		if string(w.got(owner.addr, kindData)) != "x" {
			t.Errorf("%s: the match stopped", name)
		}
		for i := 1; i <= 3; i++ {
			s := w.servers[nth(i)]
			check(t, s)
			if len(s.mesh.nodes) > maxNodes || len(s.mesh.dials) > maxDials {
				t.Fatalf("%s: %d nodes, %d dials", name, len(s.mesh.nodes), len(s.mesh.dials))
			}
			for j := 1; j <= 3; j++ {
				if n := s.mesh.node(nth(j)); i != j && (i == 1 || j == 1) && (n == nil || !n.active) {
					t.Errorf("%s: %d lost %d", name, i, j)
				}
			}
		}
	}
	intact("before")

	mark := w.servers[nth(1)]
	bad := node4(40, 0, 0, 1)
	room := func(i int) remote {
		return remote{[8]byte{9, byte(i >> 8), byte(i)}, 1, []byte{'e', byte(i >> 8), byte(i)}}
	}
	// ANNOUNCE before any PEER
	early := &evil{w: w, addr: bad, mark: nth(1), priv: ed25519.NewKeyFromSeed(make([]byte, 32)), to: mark.mesh.pub, nonce: nonceOf(9)}
	early.announce(room(1))
	if mark.mesh.node(bad) != nil {
		t.Fatal("a neighbour with no handshake")
	}
	intact("early")

	e, ok := w.dialEvil(bad, nth(1), 9)
	if !ok {
		t.Fatal("no handshake")
	}
	e.announce()
	node := mark.mesh.node(bad)
	for i := 0; i < 500; i += announceRooms {
		var rooms []remote
		for j := range announceRooms {
			rooms = append(rooms, room(i+j))
		}
		e.announce(rooms...)
		w.run(200 * time.Millisecond)
	}
	if len(node.rooms) != maxNodeRooms {
		t.Fatal(len(node.rooms), "rooms")
	}
	intact("500 rooms")

	w.run(11*time.Second, e.alive())
	e.announce(remote{oneID, 1, []byte("copy")})
	viewer.ask(kindEnter, append([]byte{0}, oneID[:]...)...) // not a room of this server
	if e := w.got(viewer.addr, kindError); e == nil || e[1] != errNoRoom {
		t.Error("copied id:", w.clients[viewer.addr])
	}
	intact("copied id")

	before := len(node.rooms)
	refused := func(name string, p []byte) {
		t.Helper()
		w.run(time.Second)
		e.send(p)
		if len(node.rooms) != before {
			t.Errorf("%s: taken", name)
		}
		intact(name)
	}
	w.run(11*time.Second, e.alive())
	before = len(node.rooms)
	for name, list := range map[string][]byte{
		"count over":  append([]byte{0, 2}, roomList([]remote{room(1)})[1:]...),
		"count under": append([]byte{0, 0}, roomList([]remote{room(1)})[1:]...),
		"count 15":    {0, 15},
		"long notice": announceList(false, []remote{{notice: make([]byte, maxNotice+1)}}),
		"no notice":   announceList(false, []remote{{}}),
		"options":     {2, 0},
	} {
		refused(name, e.signed(kindAnnounce, list))
	}
	p := e.signed(kindAnnounce, announceList(false, []remote{room(1)}))
	p[len(p)-1] ^= 1
	refused("wrong signature", p)
	e.number++
	refused("signed for another", signedPacket(kindAnnounce, e.nonce, e.number, announceList(false, []remote{room(1)}), e.priv, w.servers[nth(2)].mesh.pub))
	old := e.signed(kindAnnounce, announceList(false, []remote{room(1)}))
	e.send(old)
	w.run(11*time.Second, e.alive())
	before = len(node.rooms)
	refused("replay", old)

	// from an honest address: without its nonce, and with it (someone on the path) but not its key
	honest := mark.mesh.node(nth(3))
	for _, nonce := range [][]byte{e.nonce, honest.nonces[0][:]} {
		e.number += 1000
		w.queue = append(w.queue, datagram{signedPacket(kindAnnounce, nonce, e.number, announceList(false, []remote{room(1)}), e.priv, mark.mesh.pub), nth(3), nth(1), w.now})
		w.deliver()
	}
	if len(honest.rooms) != 1 || max(honest.got[0], honest.got[1]) >= 1000 {
		t.Error("spoofed announce", honest.rooms, honest.got)
	}
	intact("spoofed source")

	// PEERS that teaches nothing: honest ones, blocked, not internet
	l := w.list
	l.blocked = prefixes("60.0.0.0/8")
	mark.mesh.updates <- l
	w.run(time.Second, e.alive())
	dials := len(mark.mesh.dials)
	e.peers(nth(2), nth(3), node4(60, 0, 0, 1), node4(10, 0, 0, 1), node4(127, 0, 0, 1), node4(224, 0, 0, 1),
		netip.MustParseAddrPort("8.8.8.8:53"))
	if len(mark.mesh.dials) != dials {
		t.Error("PEERS added dials", len(mark.mesh.dials)-dials)
	}
	intact("PEERS")

	// an approved server's public key without the private one: refused, and the owner stays
	thief := node4(40, 0, 1, 1)
	w.clients[thief] = nil
	th := &evil{w: w, addr: thief, mark: nth(1), nonce: nonceOf(7)}
	th.send(packet(kindHello, th.nonce, make([]byte, 16)))
	forged := peerPacket(th.nonce, w.got(thief, kindChallenge), e.priv, meshVersion)
	copy(forged[headerLen+keyLen:], w.servers[nth(3)].mesh.pub)
	th.send(forged)
	if n := mark.mesh.node(thief); n != nil || w.got(thief, kindPeerOK) != nil {
		t.Error("thief", n)
	}
	intact("stolen key")

	// 200 neighbours from one address, then 200 addresses
	for i := range 200 {
		w.run(100 * time.Millisecond)
		a := netip.AddrPortFrom(netip.AddrFrom4([4]byte{40, 0, 2, 1}), uint16(2000+i))
		if x, ok := w.dialEvil(a, nth(2), byte(i)); ok {
			x.announce()
		}
	}
	same := 0
	for _, n := range w.servers[nth(2)].mesh.nodes {
		if n.addr.Addr() == netip.AddrFrom4([4]byte{40, 0, 2, 1}) {
			same++
		}
	}
	if same != maxNodesIP {
		t.Error(same, "neighbours from one address")
	}
	intact("one address")
	var flood []*evil
	each := func() {
		if w.now.UnixMilli()%1000 == 0 {
			for _, x := range flood {
				x.announce()
			}
		}
	}
	for i := range 200 {
		w.run(100*time.Millisecond, each)
		if x, ok := w.dialEvil(node4(70, 0, byte(i), 1), nth(2), byte(i)); ok {
			x.announce()
			flood = append(flood, x)
		}
	}
	mesh2 := w.servers[nth(2)].mesh
	others := 0
	for _, n := range mesh2.nodes {
		if !n.entry {
			others++
		}
	}
	if others != maxNodes-entryPlaces {
		t.Error(others, "neighbours that are not entries")
	}
	// the list's entry still gets its place
	w.start(nth(1))
	w.run(meshSilence+15*time.Second, each)
	if n := mesh2.node(nth(1)); n == nil || !n.active || !n.key.Equal(ed25519.PublicKey(mark.mesh.pub)) {
		t.Error("the restarted entry is out", n)
	}
}

// TestMeshProgram runs real servers on three loopback addresses, a closed network. It needs -bin.
func TestMeshProgram(t *testing.T) {
	if *bin == "" {
		t.Skip("no -bin")
	}
	start := time.Now()
	for _, bad := range []string{"/nonexistent", "http://example.org/servers.json"} {
		cmd := exec.Command(*bin)
		cmd.Env = []string{"METRO_LISTEN=127.0.0.1:0", "METRO_MESH=" + bad, "METRO_ROUTER=off"}
		if out, err := cmd.CombinedOutput(); err == nil || !strings.Contains(string(out), "METRO_MESH") {
			t.Errorf("%s: %v %s", bad, err, out)
		}
	}
	// a key of its own for each, made before it starts, so the list can name them
	dirs, keys := map[int]string{}, []string{}
	for i := 1; i <= 4; i++ {
		dirs[i] = t.TempDir()
		cmd := exec.Command(*bin, "key")
		cmd.Env = []string{"XDG_CONFIG_HOME=" + dirs[i]}
		out, err := cmd.Output()
		if err != nil {
			t.Fatal(err)
		}
		keys = append(keys, strings.TrimSpace(string(out)))
	}
	list := filepath.Join(t.TempDir(), "servers.json")
	entries := []string{`{"host":"127.0.0.1","port":47310,"key":"` + keys[0] + `"}`}
	for i, k := range keys[1:] { // the others are entries too: the list is where a key is approved
		entries = append(entries, fmt.Sprintf(`{"host":"127.0.0.%d","port":47310,"key":"%s"}`, i+2, k))
	}
	os.WriteFile(list, []byte(`{"format":1,"private":true,"servers":[`+strings.Join(entries, ",")+`]}`), 0o600)
	at := func(i int) netip.AddrPort {
		return netip.AddrPortFrom(netip.AddrFrom4([4]byte{127, 0, 0, byte(i)}), 47310)
	}
	logs := map[int]*bytes.Buffer{}
	run := func(i int, mesh string) *exec.Cmd {
		logs[i] = &bytes.Buffer{}
		cmd := exec.Command(*bin)
		cmd.Env = []string{"METRO_LISTEN=" + at(i).String(), "METRO_MESH=" + mesh, "METRO_ROUTER=off", "XDG_CONFIG_HOME=" + dirs[i]}
		cmd.Stderr = logs[i] // read only after Wait
		if err := cmd.Start(); err != nil {
			t.Fatal(err)
		}
		t.Cleanup(func() { cmd.Process.Kill(); cmd.Wait() })
		return cmd
	}
	// open retries until the server is up
	open := func(i int) *peer {
		c := dial(t, at(i))
		buf := make([]byte, 2048)
		for range 50 {
			c.conn.WriteToUDPAddrPort(packet(kindHello, nonceOf(1), make([]byte, 16)), c.server)
			c.conn.SetReadDeadline(time.Now().Add(100 * time.Millisecond))
			if n, _, err := c.conn.ReadFromUDPAddrPort(buf); err == nil && buf[5] == kindChallenge {
				c.conn.SetDeadline(time.Now().Add(time.Minute))
				c.token = c.ask(packet(kindOpen, nonceOf(1), append(bytes.Clone(buf[headerLen:n]), 1)), kindWelcome)[headerLen:]
				return c
			}
		}
		t.Fatal("server", i, "is not up")
		return nil
	}
	// next is the next packet of a type: STATE and late CHALLENGEs may be in between
	next := func(c *peer, kind byte) []byte {
		for {
			if r := c.read(make([]byte, 2048)); r[5] == kind {
				return r[headerLen:]
			}
		}
	}
	// listed pings the sessions and returns notice -> entry of ROOMS as c sees it
	var players []*peer
	ping := func() {
		for _, p := range players {
			p.write(packet(kindPing, p.token, nil))
		}
	}
	listed := func(c *peer) map[string]listing {
		c.write(packet(kindList, c.token, []byte{0}))
		b := next(c, kindRooms)
		out := map[string]listing{}
		for i, n := 4, int(b[3]); n > 0; n-- {
			r := listing{id: [8]byte(b[i:]), notice: b[i+15 : i+15+int(b[i+14])]}
			if a := readAddr(b[i+8:]); a.Port() != 0 {
				r.addr = a
			}
			i += 15 + len(r.notice)
			out[string(r.notice)] = r
		}
		return out
	}
	until := func(what string, limit time.Duration, done func() bool) {
		t.Helper()
		for end := time.Now().Add(limit); !done(); time.Sleep(700 * time.Millisecond) {
			if time.Now().After(end) {
				t.Fatal("never:", what)
			}
			ping()
		}
		t.Logf("%s at %v", what, time.Since(start).Round(time.Millisecond))
	}

	servers := map[int]*exec.Cmd{}
	var code []byte
	var owner []*peer
	for i := 1; i <= 3; i++ {
		servers[i] = run(i, list)
		c := open(i)
		c.write(packet(kindHost, c.token, []byte{0, byte('0' + i)}))
		next(c, kindState)
		players, owner = append(players, c), append(owner, c)
	}
	secret := open(1)
	secret.write(packet(kindHost, secret.token, []byte{optPrivate, 's'}))
	st := readState(packet(kindState, secret.token, next(secret, kindState)))
	code = []byte("\x01" + st.code)
	players = append(players, secret)
	viewers := []*peer{open(1), open(2), open(3)}
	players = append(players, viewers...)
	until("everyone sees the three rooms", 30*time.Second, func() bool {
		return len(listed(viewers[0])) == 3 && len(listed(viewers[1])) == 3 && len(listed(viewers[2])) == 3
	})

	// the player of the third enters the second's room by the address in ROOMS
	there := listed(viewers[2])["2"]
	if there.addr != at(2) {
		t.Fatal("room 2 at", there.addr)
	}
	guest := open(2)
	players = append(players, guest)
	guest.write(packet(kindEnter, guest.token, append([]byte{0}, there.id[:]...)))
	next(guest, kindState)
	guest.write(packet(kindData, guest.token, []byte("hi")))
	if got := next(owner[1], kindData); string(got) != "hi" {
		t.Fatalf("DATA %q", got)
	}
	// a code of the first asked at the third
	viewers[2].write(packet(kindEnter, viewers[2].token, code))
	if to := readAddr(next(viewers[2], kindMoved)); to != at(1) {
		t.Fatal("MOVED", to)
	}
	viewers[0].write(packet(kindEnter, viewers[0].token, code))
	if b := next(viewers[0], kindState); b[2] != roleGuest {
		t.Fatal("not in by code", b)
	}

	// the second dies
	servers[2].Process.Kill()
	servers[2].Wait()
	players = []*peer{owner[0], owner[2], secret, viewers[0], viewers[2]}
	until("the dead server's room is gone", 12*time.Second, func() bool {
		_, one := listed(viewers[0])["2"]
		_, three := listed(viewers[2])["2"]
		return !one && !three
	})
	// a fourth joins
	run(4, list)
	late := open(4)
	players = append(players, late)
	late.write(packet(kindHost, late.token, []byte{0, '4'}))
	next(late, kindState)
	until("the new server is seen", 30*time.Second, func() bool {
		_, one := listed(viewers[0])["4"]
		_, three := listed(viewers[2])["4"]
		return one && three && len(listed(late)) == 3
	})
	if d := time.Since(start); d > time.Minute {
		t.Error("took", d)
	}

	// outside a mesh: a short code
	run(5, "off")
	alone := open(5)
	alone.write(packet(kindHost, alone.token, []byte{optPrivate, 'x'}))
	if st := readState(packet(kindState, alone.token, next(alone, kindState))); len(st.code) != codeLen {
		t.Error("code", st.code)
	}

	for i, cmd := range map[int]*exec.Cmd{1: servers[1], 3: servers[3]} {
		cmd.Process.Signal(syscall.SIGTERM)
		if err := cmd.Wait(); err != nil {
			t.Errorf("server %d: %v", i, err)
		}
		log := logs[i].String()
		t.Logf("server %d:\n%s", i, log)
		for _, s := range []string{"127.0.0.", st.code, string(secret.token), fmt.Sprintf("%x", secret.token)} {
			if strings.Contains(log, s) {
				t.Errorf("log of %d carries %q", i, s)
			}
		}
	}
}

// Forged PEERs from one address must not keep two servers from linking.
func TestPeerFlood(t *testing.T) {
	{
		w := newNetwork(t, nth(1), nth(2))
		// the attacker has a cookie of each server and their public keys; its signature is garbage
		m := node4(40, 0, 0, 1)
		w.servers = map[netip.AddrPort]*server{}
		w.start(nth(1))
		w.stop(nth(1))
		s1, s2 := w.start(nth(1)), (*server)(nil)
		forge := func(s *server, other netip.AddrPort) []byte {
			nonce := nonceOf(5)
			pub := pubAt(other)
			body := append(bytes.Clone(s.cookie(m, nonce, w.now.Unix()/cookiePeriod)), pub[:]...)
			body = binary.LittleEndian.AppendUint16(body, meshVersion)
			return packet(kindPeer, nonce, append(body, make([]byte, 64)...))
		}
		// 2000 forged PEERs a second against a refill of 20: a real one finds a token once in 100 times.
		// The harness has steps of 100 ms, so the bucket is emptied, by forged packets, before 99 % of the deliveries.
		w.cut = func(from, to netip.AddrPort) bool {
			if w.rng.IntN(100) > 0 {
				for range 25 {
					s1.handle(forge(s1, nth(2)), m, w.now)
					if s2 != nil {
						s2.handle(forge(s2, nth(1)), m, w.now)
					}
				}
			}
			return false
		}
		flood := func() {}
		w.run(5*time.Second, flood)
		s2 = w.start(nth(2))
		at := time.Duration(-1)
		for i := range 600 {
			w.run(time.Second, flood)
			if w.activeAt(nth(1)) == 1 && w.activeAt(nth(2)) == 1 {
				at = time.Duration(i+1) * time.Second
				break
			}
		}
		if at < 0 || at > 10*time.Second {
			t.Errorf("linked after %v (-1ns: not in 10 min)", at)
		}
	}
}
