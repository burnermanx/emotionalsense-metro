// The server mesh: servers tell each other their public rooms; a match stays on one of them. See
// "Between servers" in PROTOCOL.md. Owned by the server's goroutine, like everything in server.go.
// Every method is safe on a server without a mesh (s.mesh == nil).
package main

import (
	"bytes"
	"crypto/ed25519"
	"crypto/hmac"
	"crypto/rand"
	"crypto/sha256"
	"encoding/binary"
	"log"
	mrand "math/rand/v2"
	"net/netip"
	"slices"
	"time"
)

const (
	maxNodes     = 64
	entryPlaces  = 32 // of maxNodes, kept for the list's entries
	maxNodesIP   = 2
	maxNodeRooms = 64
	maxDials     = 128

	meshSilence   = 30 * time.Second // a server not heard for this long is gone
	roomSilence   = 10 * time.Second // and a room not repeated for this long
	announceEvery = 3 * time.Second  // give or take half a second
	peersEvery    = time.Minute
	peersMin      = 30 * time.Second
	firstRetry    = 5 * time.Second // doubles up to maxRetry
	maxRetry      = 5 * time.Minute
	learnedTries  = 5
	forgetAfter   = time.Hour

	prefixLen = 4 // of the code: which server

	// meshVersion is added to by hand, in a release where the mesh's behaviour changed from the
	// previous release. A neighbour more than versionWindow away is refused. It is what the server says of
	// itself: it catches an old one, not a liar.
	meshVersion   = 1
	versionWindow = 2
)

// noKey stands for the receiver's key in a PEER's signature: who dials does not know it yet.
var noKey [ed25519.PublicKeySize]byte

type remoteRoom struct {
	remote
	seen time.Time
}

// node is a neighbour that proved its address. It is listed only once active: a signed packet came.
type node struct {
	addr   netip.AddrPort
	key    ed25519.PublicKey
	prefix string
	nonces [2][keyLen]byte // the one drawn here and the one accepted from it
	latest int             // the one to send
	entry  bool
	active bool
	seen   time.Time
	got    [2]uint32      // last number, under each nonce
	seenAs netip.AddrPort // this server, as the neighbour saw it (PEER_OK)
	closed bool           // it says nobody can reach it
	rate   bucket
	checks bucket           // CHECKs passed on for it
	intros bucket           // INTROs sent to it
	peers  []netip.AddrPort // its last PEERS

	nextAnnounce, nextPeers, peersAt time.Time
	rooms                            []remoteRoom
}

const (
	dialIdle = iota
	dialHello
	dialPeer
	dialDone
)

type attempt struct {
	addr         netip.AddrPort
	entry, self  bool
	nonce        [keyLen]byte
	state, tries int
	next, gaveUp time.Time
}

type mesh struct {
	pub     ed25519.PublicKey
	priv    ed25519.PrivateKey
	prefix  string
	number  uint32 // of the last signed packet
	list    netList
	updates chan netList
	trust   map[[32]byte]bool // METRO_TRUST
	block   []netip.Prefix    // METRO_BLOCK
	version uint16
	told    bool    // the log already said that this server is old
	nodes   []*node // in order of arrival
	dials   []*attempt

	hellos, peers bucket
	reach         reach
}

func newMesh(priv ed25519.PrivateKey) *mesh {
	pub := priv.Public().(ed25519.PublicKey)
	return &mesh{pub: pub, priv: priv, prefix: codePrefix(pub), version: meshVersion, updates: make(chan netList, 1)}
}

// joinMesh reads METRO_MESH and starts following the server list.
func (s *server) joinMesh(value string, priv ed25519.PrivateKey) error {
	f, err := newFetcher(value)
	if f == nil {
		return err
	}
	s.mesh = newMesh(priv)
	// what is already in hand, for the first line of the log: a local file, or the built-in copy
	s.mesh.list.keys, s.mesh.list.read = f.last.keys(), f.path != ""
	go f.run(s.mesh.updates)
	return nil
}

// approved says whether a neighbour with this key is taken: on the list in use, or in METRO_TRUST.
func (m *mesh) approved(key []byte) bool {
	k := [32]byte(key)
	return m.list.keys[k] || m.trust[k]
}

// approval is what status says of this server's own key.
func (m *mesh) approval() string {
	switch {
	case m == nil:
		return "unknown"
	case m.list.keys[[32]byte(m.pub)]:
		return "yes"
	case m.list.read:
		return "no"
	}
	return "unknown"
}

// compatible refuses a neighbour outside the version window, and says so if the old one is this one.
func (m *mesh) compatible(theirs uint16) bool {
	d := int(theirs) - int(m.version)
	if d > versionWindow && !m.told {
		m.told = true
		log.Printf("mesh: this server is too old for a neighbour (version %d, the neighbour has %d): update it", m.version, theirs)
	}
	return d >= -versionWindow && d <= versionWindow
}

// codePrefix is the first 20 bits of SHA-256(key) in the code's alphabet.
func codePrefix(key []byte) string {
	h := sha256.Sum256(key)
	v := uint32(h[0])<<12 | uint32(h[1])<<4 | uint32(h[2])>>4
	var b [prefixLen]byte
	for i := range b {
		b[i] = codeAlphabet[v>>(15-5*i)&31]
	}
	return string(b[:])
}

func (m *mesh) ownPrefix() string {
	if m == nil {
		return ""
	}
	return m.prefix
}

func (m *mesh) node(a netip.AddrPort) *node {
	if i := slices.IndexFunc(m.nodes, func(n *node) bool { return n.addr == a }); i >= 0 {
		return m.nodes[i]
	}
	return nil
}

func (m *mesh) dial(a netip.AddrPort) *attempt {
	if i := slices.IndexFunc(m.dials, func(d *attempt) bool { return d.addr == a }); i >= 0 {
		return m.dials[i]
	}
	return nil
}

func (m *mesh) usable(a netip.AddrPort) bool {
	return allowed(a, m.list.private) && !m.list.blocks(a.Addr()) && !blocks(m.block, a.Addr())
}

func (m *mesh) active() (out []*node) {
	for _, n := range m.nodes {
		if n.active {
			out = append(out, n)
		}
	}
	return
}

// elsewhere is the server of another one's code.
func (m *mesh) elsewhere(code string) (netip.AddrPort, bool) {
	if m == nil || len(code) != prefixLen+codeLen || code[:prefixLen] == m.prefix {
		return netip.AddrPort{}, false
	}
	for _, n := range m.nodes {
		if n.active && n.prefix == code[:prefixLen] {
			return n.addr, true
		}
	}
	return netip.AddrPort{}, false
}

// rooms gives the other servers' rooms of an edition, one from each server in turn, so that one with
// many does not push the rest out of the first page.
func (m *mesh) rooms(edition byte, add func(listing)) {
	if m == nil {
		return
	}
	nodes := m.active()
	at := make([]int, len(nodes))
	for more := true; more; {
		more = false
		for i, n := range nodes {
			for at[i] < len(n.rooms) && n.rooms[at[i]].edition != edition {
				at[i]++
			}
			if at[i] < len(n.rooms) {
				r := n.rooms[at[i]]
				add(listing{id: r.id, addr: n.addr, notice: r.notice})
				at[i]++
				more = true
			}
		}
	}
}

// servers answers SERVERS.
func (s *server) servers(c *session) {
	var addrs []netip.AddrPort
	if s.mesh != nil {
		for _, n := range s.mesh.active() {
			if !n.closed {
				addrs = append(addrs, n.addr)
			}
		}
	}
	s.out(packet(kindServerList, c.token[:], serverList(addrs)), c.addr)
}

// meshPacket treats what belongs to the mesh; false leaves the packet to handle().
func (s *server) meshPacket(kind byte, key, body, p []byte, from netip.AddrPort, now time.Time) bool {
	m := s.mesh
	if m == nil {
		return false
	}
	switch kind {
	case kindChallenge: // only the answer to a dial in progress
		d := m.dial(from)
		if d == nil || d.state != dialHello || !bytes.Equal(key, d.nonce[:]) {
			return false
		}
		d.state = dialPeer
		s.out(peerPacket(key, body, m.priv, m.version), from)
	case kindPeer:
		s.meshPeer(key, body, p, from, now)
	case kindPeerOK:
		d := m.dial(from)
		if d == nil || d.state != dialPeer || !bytes.Equal(key, d.nonce[:]) {
			return true
		}
		if pub := body[:ed25519.PublicKeySize]; m.pub.Equal(ed25519.PublicKey(pub)) {
			d.self = true
		} else if !m.approved(pub) {
			s.drops.auth++
		} else if !m.compatible(binary.LittleEndian.Uint16(body[ed25519.PublicKeySize+addrLen:])) {
			return true
		} else if n := s.meshRegister(from, pub, d.nonce, 0, now); n != nil {
			n.seenAs = readAddr(body[ed25519.PublicKeySize:])
			d.state = dialDone
		}
	case kindKnock:
		s.knocked(key, from)
	case kindAnnounce, kindPeers, kindCheck, kindIntro:
		s.meshSigned(kind, key, body, p, from, now)
	default:
		return false
	}
	return true
}

func (s *server) meshPeer(nonce, body, p []byte, from netip.AddrPort, now time.Time) {
	m := s.mesh
	if !m.usable(from) {
		return
	}
	period := now.Unix() / cookiePeriod
	if !hmac.Equal(body[:keyLen], s.cookie(from, nonce, period)) && !hmac.Equal(body[:keyLen], s.cookie(from, nonce, period-1)) {
		s.drops.auth++
		return
	}
	pub := body[keyLen : keyLen+ed25519.PublicKeySize]
	if m.pub.Equal(ed25519.PublicKey(pub)) { // I am on the list: the dial that drew this nonce is me
		for _, d := range m.dials {
			if d.state != dialIdle && bytes.Equal(d.nonce[:], nonce) {
				d.self = true
			}
		}
		return
	}
	if !m.approved(pub) {
		s.drops.auth++
		return
	}
	if !s.opens[s.slot(from.Addr())].take(now, 10, 20, 1) || !m.peers.take(now, 200, 200, 1) {
		return
	}
	if !verifySigned(p, pub, noKey[:]) {
		s.drops.auth++
		return
	}
	answer := func() {
		body := appendAddr(bytes.Clone(m.pub), from)
		s.out(packet(kindPeerOK, nonce, binary.LittleEndian.AppendUint16(body, m.version)), from)
	}
	if !m.compatible(binary.LittleEndian.Uint16(body[keyLen+ed25519.PublicKeySize:])) {
		answer() // not registered; the old one of the two reads it in its log
		return
	}
	if s.meshRegister(from, pub, [keyLen]byte(nonce), 1, now) != nil {
		answer()
	}
}

// meshRegister records a neighbour that proved its address; nil when there is no place for it. side
// says whose nonce this is: 0 drawn here, 1 drawn there. The same address with another key is a
// restarted server: its rooms go and it has to prove itself again.
func (s *server) meshRegister(from netip.AddrPort, key []byte, nonce [keyLen]byte, side int, now time.Time) *node {
	m := s.mesh
	n := m.node(from)
	prefix := codePrefix(key)
	// two keys with one code prefix: the second would take the first one's players
	if slices.ContainsFunc(m.nodes, func(x *node) bool { return x != n && x.prefix == prefix && !x.key.Equal(ed25519.PublicKey(key)) }) {
		return nil
	}
	if n == nil {
		entry := slices.Contains(m.list.entries, from)
		others, same := 0, 0
		for _, x := range m.nodes {
			if !x.entry {
				others++
				if x.addr.Addr() == from.Addr() {
					same++
				}
			}
		}
		if !entry && (others >= maxNodes-entryPlaces || same >= maxNodesIP) || len(m.nodes) >= maxNodes {
			return nil
		}
		n = &node{addr: from, entry: entry}
		m.nodes = append(m.nodes, n)
	}
	d := m.dial(from)
	if !bytes.Equal(n.key, key) {
		*n = node{addr: from, entry: n.entry, key: bytes.Clone(key), prefix: prefix, seen: now,
			nonces: [2][keyLen]byte{nonce, nonce}}
		if d != nil && d.state != dialIdle {
			n.nonces[0] = d.nonce
		}
	}
	if n.nonces[side] != nonce { // a new nonce counts from zero again: the neighbour may have restarted
		n.nonces[side], n.got[side] = nonce, 0
		if n.nonces[1-side] == nonce {
			n.got[side] = n.got[1-side]
		}
	}
	n.latest = side
	if d != nil {
		d.tries, d.gaveUp = 0, time.Time{}
	}
	return n
}

// meshSigned takes an ANNOUNCE, PEERS, CHECK or INTRO. The cheap checks come first: whoever does not see the traffic
// cannot make the server verify signatures.
func (s *server) meshSigned(kind byte, nonce, body, p []byte, from netip.AddrPort, now time.Time) {
	m := s.mesh
	n := m.node(from)
	if n == nil || !bytes.Equal(nonce, n.nonces[0][:]) && !bytes.Equal(nonce, n.nonces[1][:]) {
		s.drops.auth++
		return
	}
	if !n.rate.take(now, 10, 20, 1) {
		return
	}
	number := binary.LittleEndian.Uint32(body)
	// the counter is the nonce's: both slots may carry the same one
	var got uint32
	for i := range n.nonces {
		if bytes.Equal(nonce, n.nonces[i][:]) {
			got = max(got, n.got[i])
		}
	}
	if number <= got {
		return
	}
	list := body[4 : len(body)-ed25519.SignatureSize]
	var rooms []remote
	var addrs []netip.AddrPort
	var ok bool
	switch kind {
	case kindAnnounce:
		if list[0]&^annClosed == 0 {
			rooms, ok = readRooms(list[1:])
		}
	case kindPeers:
		if addrs, ok = readServers(list); ok && !n.peersAt.IsZero() && now.Sub(n.peersAt) < peersMin {
			return
		}
	default:
		ok = true // parse() checked it
	}
	if !ok {
		s.drops.malformed++
		return
	}
	if !verifySigned(p, n.key, m.pub) {
		s.drops.auth++
		return
	}
	first := !n.active
	for i := range n.nonces {
		if bytes.Equal(nonce, n.nonces[i][:]) {
			n.got[i] = number
		}
	}
	n.seen, n.active = now, true
	if first { // one node for each key: the old record goes only now that the new one proved itself
		m.nodes = slices.DeleteFunc(m.nodes, func(x *node) bool { return x != n && x.key.Equal(n.key) })
	}
	switch kind {
	case kindAnnounce:
		n.closed = list[0]&annClosed != 0
		for _, r := range rooms {
			r.notice = bytes.Clone(r.notice) // p is the read buffer
			if i := slices.IndexFunc(n.rooms, func(x remoteRoom) bool { return x.id == r.id }); i >= 0 {
				n.rooms[i] = remoteRoom{r, now}
			} else if len(n.rooms) < maxNodeRooms {
				n.rooms = append(n.rooms, remoteRoom{r, now})
			}
		}
	case kindPeers:
		n.peersAt, n.peers = now, addrs
		for _, a := range addrs {
			if len(m.dials) < maxDials && m.usable(a) && m.node(a) == nil && m.dial(a) == nil {
				m.dials = append(m.dials, &attempt{addr: a, next: now})
			}
		}
	case kindCheck:
		s.meshCheck(n, list, now)
	case kindIntro:
		s.meshIntro(n, list, now)
	}
	if first {
		s.meshSendPeers(n, now)
	}
}

func (s *server) meshSendPeers(n *node, now time.Time) {
	m := s.mesh
	var addrs []netip.AddrPort
	for _, x := range m.active() {
		if x != n && !x.closed {
			addrs = append(addrs, x.addr)
		}
	}
	m.number++
	s.out(signedPacket(kindPeers, n.nonces[n.latest][:], m.number, serverList(addrs), m.priv, n.key), n.addr)
	n.nextPeers = now.Add(peersEvery)
}

// meshList takes a new server list into use.
func (s *server) meshList(l netList, now time.Time) {
	m := s.mesh
	m.list = l
	m.nodes = slices.DeleteFunc(m.nodes, func(n *node) bool { return !m.usable(n.addr) || !m.approved(n.key) })
	m.dials = slices.DeleteFunc(m.dials, func(d *attempt) bool { return !m.usable(d.addr) })
	for _, d := range m.dials {
		d.entry = slices.Contains(l.entries, d.addr)
		if d.self { // "not me" is asked again after each read
			d.self, d.next = false, now
		}
		if d.entry {
			d.gaveUp = time.Time{}
		}
	}
	for _, a := range l.entries {
		if m.usable(a) && m.dial(a) == nil {
			m.dials = append(m.dials, &attempt{addr: a, entry: true, next: now})
		}
	}
	others := 0
	m.nodes = slices.DeleteFunc(m.nodes, func(n *node) bool {
		if n.entry = slices.Contains(l.entries, n.addr); !n.entry {
			others++
		}
		return !n.entry && others > maxNodes-entryPlaces
	})
	for i := len(m.dials) - 1; i >= 0 && len(m.dials) > maxDials; i-- {
		if !m.dials[i].entry {
			m.dials = slices.Delete(m.dials, i, i+1)
		}
	}
}

// meshDial sends the HELLOs that are due, entries first.
func (s *server) meshDial(now time.Time) {
	m := s.mesh
	m.dials = slices.DeleteFunc(m.dials, func(d *attempt) bool {
		return !d.entry && !d.gaveUp.IsZero() && now.Sub(d.gaveUp) >= forgetAfter
	})
	hold := m.reach.holding(now)
	if hold && (now.Before(m.reach.nextHop) || len(m.active()) > 0) {
		return
	}
	for _, entry := range []bool{true, false} {
		if hold && !entry {
			return
		}
		for _, d := range m.dials {
			if d.entry != entry || d.self || !d.gaveUp.IsZero() || now.Before(d.next) || m.node(d.addr) != nil {
				continue
			}
			if !entry && d.tries >= learnedTries {
				d.gaveUp = now
				continue
			}
			if !m.hellos.take(now, 5, 5, 1) {
				return
			}
			rand.Read(d.nonce[:])
			d.state = dialHello
			d.next = now.Add(min(firstRetry<<min(d.tries, 6), maxRetry))
			d.tries++
			s.out(packet(kindHello, d.nonce[:], make([]byte, keyLen)), d.addr)
			if hold {
				m.reach.nextHop = now.Add(entryEvery)
				return
			}
		}
	}
}

// meshTick is the end of tick(): new list, expiry, dials, announcements and the log.
func (s *server) meshTick(now time.Time) {
	m := s.mesh
	if m == nil {
		return
	}
	select {
	case l := <-m.updates:
		s.meshList(l, now)
	default:
	}
	m.nodes = slices.DeleteFunc(m.nodes, func(n *node) bool {
		n.rooms = slices.DeleteFunc(n.rooms, func(r remoteRoom) bool { return now.Sub(r.seen) >= roomSilence })
		if now.Sub(n.seen) < meshSilence {
			return false
		}
		if n.active { // back to the dial queue; one that never spoke is not worth it
			if d := m.dial(n.addr); d != nil {
				d.state, d.tries, d.next, d.gaveUp = dialIdle, 0, now, time.Time{}
			} else if len(m.dials) < maxDials {
				m.dials = append(m.dials, &attempt{addr: n.addr, next: now})
			}
		}
		return true
	})
	s.reachTick(now)
	s.meshDial(now)
	s.meshAnnounce(now)
}

func (s *server) meshAnnounce(now time.Time) {
	m := s.mesh
	var lists [][]byte // the same for every neighbour: only the signature changes
	for _, n := range m.nodes {
		if now.Add(500 * time.Millisecond).Before(n.nextAnnounce) { // the nearest tick
			continue
		}
		if lists == nil {
			var mine []remote
			for _, r := range s.rooms { // the oldest first
				if !r.private && r.guest == nil && len(mine) < maxNodeRooms {
					mine = append(mine, remote{r.id, r.edition, r.notice})
				}
			}
			for chunk := range slices.Chunk(mine, announceRooms) {
				lists = append(lists, announceList(m.reach.port == portClosed, chunk))
			}
			if lists == nil {
				lists = [][]byte{announceList(m.reach.port == portClosed, nil)} // a sign of life
			}
		}
		for _, list := range lists {
			m.number++
			s.out(signedPacket(kindAnnounce, n.nonces[n.latest][:], m.number, list, m.priv, n.key), n.addr)
		}
		n.nextAnnounce = now.Add(announceEvery - 500*time.Millisecond + mrand.N(time.Second))
		if n.active && !now.Before(n.nextPeers) {
			s.meshSendPeers(n, now)
		}
	}
}
