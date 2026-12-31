// Sessions, rooms and relay. One goroutine owns all of it: no locks. Time is always an argument.
package main

import (
	"bytes"
	"crypto/hmac"
	"crypto/rand"
	"crypto/sha256"
	"crypto/subtle"
	"encoding/binary"
	"hash/maphash"
	"net/netip"
	"slices"
	"sync/atomic"
	"time"
)

const (
	maxSessions      = 1024
	maxSessionsPerIP = 16
	maxRoomsPerIP    = 2
	silence          = 15 * time.Second
	kickBan          = 10 * time.Second
	cookiePeriod     = 30 // seconds
	ipSlots          = 4096
	udpOverhead      = 28  // IPv4 + UDP header
	allCodesRate     = 200 // wrong codes a second, from everybody; the limit per address is what slows guessing
)

// bucket is a token bucket; the zero value starts full.
type bucket struct {
	tokens float64
	last   time.Time
}

func (b *bucket) refill(now time.Time, rate, burst float64) {
	if b.last.IsZero() {
		b.tokens = burst
	} else if d := now.Sub(b.last).Seconds(); d > 0 {
		b.tokens = min(burst, b.tokens+d*rate)
	}
	b.last = now
}

func (b *bucket) take(now time.Time, rate, burst, cost float64) bool {
	b.refill(now, rate, burst)
	if b.tokens < cost {
		return false
	}
	b.tokens -= cost
	return true
}

type session struct {
	addr         netip.AddrPort
	nonce, token [keyLen]byte
	previous     [keyLen]byte // the nonce of the session this one replaced; zero if none
	edition      byte
	seen         time.Time
	room         *room
	reason       byte
	number       uint16 // of the last STATE sent

	packets, octets, control bucket
}

type room struct {
	id           [8]byte
	code         string
	private      bool
	edition      byte
	notice       []byte
	owner, guest *session
	slot         uint16 // of the guest, or of the last one
	banned       map[netip.Addr]time.Time
	asked        bool // the owner chose the id, to move here: ENTER by it works even when private
}

type drops struct{ source, malformed, rate, auth, nopeer, panics, blocked uint64 }

type server struct {
	send     func(p []byte, to netip.AddrPort)
	knock    func(p []byte, to netip.AddrPort) // from a port nobody was written to
	port     uint16                            // listened on, for the log
	key      string                            // this server's public key, for status
	poke     chan struct{}                     // asks the router again; may be nil
	maxRooms int
	maxKbps  int

	sessions map[netip.AddrPort]*session
	rooms    []*room        // in creation order
	mesh     *mesh          // nil: not in a mesh
	block    []netip.Prefix // METRO_BLOCK

	secret                        [32]byte
	seed                          maphash.Seed
	hellos, badCodes              [ipSlots]bucket // by hash of the address: memory does not grow with spoofed ones
	allHellos, allOpens, allCodes bucket
	meets, opens                  [ipSlots]bucket
	knocks                        bucket

	sent     int // bytes since the last tick
	lastTick time.Time
	bps      float64 // average output, bits per second
	drops    drops
	refused  [len(reasons)]uint64 // ERRORs sent, by reason
	packets  [2]uint64            // in, out
	octets   [2]uint64            // in, out, with the IP and UDP headers
	latest   atomic.Pointer[stats]
	router   *atomic.Pointer[routerState] // nil: nobody asked a router
	started  time.Time
}

func newServer(maxRooms, maxKbps int, send func([]byte, netip.AddrPort)) *server {
	s := &server{send: send, knock: send, maxRooms: maxRooms, maxKbps: maxKbps,
		sessions: map[netip.AddrPort]*session{}, seed: maphash.MakeSeed()}
	rand.Read(s.secret[:])
	return s
}

func (s *server) out(p []byte, to netip.AddrPort) {
	s.sent += len(p) + udpOverhead
	s.packets[1]++
	s.octets[1] += uint64(len(p) + udpOverhead)
	s.send(p, to)
}

func (s *server) slot(ip netip.Addr) uint64 { return maphash.Comparable(s.seed, ip) % ipSlots }

func (s *server) cookie(from netip.AddrPort, nonce []byte, period int64) []byte {
	m := hmac.New(sha256.New, s.secret[:])
	ip := from.Addr().As16()
	m.Write(ip[:])
	m.Write(binary.LittleEndian.AppendUint16(nil, from.Port()))
	m.Write(nonce)
	m.Write(binary.LittleEndian.AppendUint64(nil, uint64(period)))
	return m.Sum(nil)[:keyLen]
}

// handle treats one datagram. It may rewrite p (DATA is forwarded in the same buffer).
func (s *server) handle(p []byte, from netip.AddrPort, now time.Time) {
	ip := from.Addr()
	if from.Port() == 0 || !ip.IsValid() || ip.IsMulticast() || ip.IsUnspecified() || ip == netip.AddrFrom4([4]byte{255, 255, 255, 255}) {
		s.drops.source++
		return
	}
	if blocks(s.block, ip) {
		s.drops.blocked++
		return
	}
	if len(p) >= headerLen+2 && [4]byte(p[:4]) == magic && p[4] != protoVersion && p[5] == kindHello {
		if s.allowHello(ip, now) {
			s.out(packet(kindVersion, nil, []byte{protoVersion, protoVersion}), from)
		}
		return
	}
	kind, key, body, ok := parse(p)
	if ok && s.meshPacket(kind, key, body, p, from, now) {
		return
	}
	if !ok || kind >= kindChallenge { // a server's packet is never answered, or two servers could loop
		s.drops.malformed++
		return
	}
	switch kind {
	case kindHello:
		if s.allowHello(ip, now) {
			s.out(packet(kindChallenge, key, s.cookie(from, key, now.Unix()/cookiePeriod)), from)
		}
		return
	case kindOpen:
		s.open(from, key, body, now)
		return
	}
	c := s.sessions[from]
	if c == nil || subtle.ConstantTimeCompare(c.token[:], key) != 1 {
		s.drops.auth++
		return
	}
	c.seen = now
	if kind == kindData {
		s.relay(c, p, now)
		return
	}
	cost := 1.0
	switch kind {
	case kindList: // the longest reply; the game asks every 3 s
		cost = 10
	case kindServers:
		cost = 5
	case kindMeet:
		cost = 2
	}
	if !c.control.take(now, 10, 20, cost) {
		s.drops.rate++
		return
	}
	switch kind {
	case kindPing:
		s.state(c)
	case kindList:
		s.list(c, body[0])
	case kindServers:
		s.servers(c)
	case kindHost:
		s.host(c, body, now)
	case kindEnter:
		s.enter(c, body, now)
	case kindMeet:
		s.meet(c, body, now)
	case kindKick:
		s.kick(c, binary.LittleEndian.Uint16(body), now)
	case kindLeave:
		var peer *session
		if c.room != nil && c.room.id == [8]byte(body) {
			peer = s.leave(c, whyYouLeft)
		}
		s.state(c)
		s.state(peer)
	}
}

func (s *server) allowHello(ip netip.Addr, now time.Time) bool {
	if s.hellos[s.slot(ip)].take(now, 10, 20, 1) && s.allHellos.take(now, 2000, 2000, 1) {
		return true
	}
	s.drops.rate++
	return false
}

func (s *server) open(from netip.AddrPort, nonce, body []byte, now time.Time) {
	period := now.Unix() / cookiePeriod
	if !hmac.Equal(body[:keyLen], s.cookie(from, nonce, period)) && !hmac.Equal(body[:keyLen], s.cookie(from, nonce, period-1)) {
		s.drops.auth++
		return
	}
	// per address first, so that one sender cannot use up what is for everybody
	if !s.opens[s.slot(from.Addr())].take(now, 10, 20, 1) || !s.allOpens.take(now, 2000, 2000, 1) {
		s.drops.rate++
		return
	}
	c := s.sessions[from]
	if c != nil && c.nonce == [keyLen]byte(nonce) {
		c.seen = now
		s.out(packet(kindWelcome, nonce, c.token[:]), from)
		return
	}
	var previous [keyLen]byte
	if c != nil {
		// shortcut: only the last session is remembered; after two replacements within 60 s, a
		// late copy of the first OPEN still ends the current one.
		if c.previous != ([keyLen]byte{}) && c.previous == [keyLen]byte(nonce) {
			s.drops.auth++
			return
		}
		previous = c.nonce
		peer := s.leave(c, whyYouLeft)
		delete(s.sessions, from)
		s.state(peer)
	}
	same := 0
	for a := range s.sessions {
		if a.Addr() == from.Addr() {
			same++
		}
	}
	switch {
	case len(s.sessions) >= maxSessions:
		s.refused[errFull]++
		s.out(packet(kindError, nonce, []byte{kindOpen, errFull}), from)
	case same >= maxSessionsPerIP:
		s.refused[errYourAddress]++
		s.out(packet(kindError, nonce, []byte{kindOpen, errYourAddress}), from)
	default:
		c = &session{addr: from, nonce: [keyLen]byte(nonce), previous: previous, edition: body[keyLen], seen: now}
		rand.Read(c.token[:])
		s.sessions[from] = c
		s.out(packet(kindWelcome, nonce, c.token[:]), from)
	}
}

func peerOf(c *session) *session {
	switch r := c.room; {
	case r == nil:
		return nil
	case r.owner == c:
		return r.guest
	default:
		return r.owner
	}
}

// relay forwards a DATA packet to the other side, with that side's token in place of the sender's.
func (s *server) relay(c *session, p []byte, now time.Time) {
	if !c.packets.take(now, 240, 240, 1) || !c.octets.take(now, 32<<10, 64<<10, float64(len(p))) {
		s.drops.rate++
		return
	}
	peer := peerOf(c)
	if peer == nil {
		s.drops.nopeer++
		return
	}
	copy(p[8:headerLen], peer.token[:])
	s.out(p, peer.addr)
}

// state sends c its current STATE; nil is accepted.
func (s *server) state(c *session) {
	if c == nil {
		return
	}
	c.number++
	st := stateInfo{number: c.number, reason: c.reason}
	if r := c.room; r != nil {
		st.id = r.id
		if r.guest != nil {
			st.slot = r.slot
		}
		if r.owner == c {
			st.role, st.code = roleOwner, r.code
		} else {
			st.role, st.notice = roleGuest, r.notice
		}
	}
	s.out(packet(kindState, c.token[:], st.body()), c.addr)
}

func (s *server) fail(c *session, kind, reason byte) {
	s.refused[reason]++
	s.out(packet(kindError, c.token[:], []byte{kind, reason}), c.addr)
}

// leave is the only place a session is unlinked from its room. why is c's reason; it returns the
// other side, which the caller tells.
func (s *server) leave(c *session, why byte) *session {
	r, peer := c.room, peerOf(c)
	if r == nil {
		return nil
	}
	c.room, c.reason = nil, why
	if peer != nil {
		switch why {
		case whyYouLeft:
			peer.reason = whyPeerLeft
		case whyPeerLost:
			peer.reason = whyPeerLost
		default:
			peer.reason = whyNone
		}
	}
	if r.owner == c {
		if peer != nil {
			peer.room = nil
		}
		s.rooms = slices.DeleteFunc(s.rooms, func(x *room) bool { return x == r })
	} else {
		r.guest = nil
	}
	return peer
}

func (s *server) list(c *session, page byte) {
	total := 0
	var out []listing
	add := func(l listing) {
		if total/pageRooms == int(page) {
			out = append(out, l)
		}
		total++
	}
	for _, r := range s.rooms {
		if !r.private && r.guest == nil && r.edition == c.edition {
			add(listing{id: r.id, notice: r.notice})
		}
	}
	s.mesh.rooms(c.edition, add)
	s.out(packet(kindRooms, c.token[:], roomsBody(page, uint16(total), out)), c.addr)
}

func (s *server) host(c *session, body []byte, now time.Time) {
	var wanted [ticketLen]byte // the id asked for; zero: any
	notice := body[1:]
	if body[0]&optID != 0 {
		wanted, notice = [ticketLen]byte(body[1:]), body[1+ticketLen:]
	}
	if r := c.room; r != nil {
		if r.owner != c {
			s.fail(c, kindHost, errInRoom)
			return
		}
		changed := !bytes.Equal(r.notice, notice)
		r.notice = bytes.Clone(notice)
		s.state(c)
		if changed {
			s.state(r.guest)
		}
		return
	}
	mine := 0
	for _, r := range s.rooms {
		if r.owner.addr.Addr() == c.addr.Addr() {
			mine++
		}
	}
	switch {
	case body[0]&optID != 0 && (wanted == [ticketLen]byte{} || s.find(func(r *room) bool { return r.id == wanted }) != nil):
		s.fail(c, kindHost, errBusy)
	case len(s.rooms) >= s.maxRooms || s.bps > float64(s.maxKbps)*1000:
		s.fail(c, kindHost, errFull)
	case mine >= maxRoomsPerIP:
		s.fail(c, kindHost, errYourAddress)
	default:
		r := &room{private: body[0]&optPrivate != 0, edition: c.edition, notice: bytes.Clone(notice), owner: c, code: s.newCode()}
		r.asked = body[0]&optID != 0
		if r.id = wanted; !r.asked {
			rand.Read(r.id[:])
		}
		s.rooms = append(s.rooms, r)
		c.room, c.reason = r, whyNone
		s.state(c)
	}
}

func (s *server) newCode() string {
	for {
		var b [codeLen]byte
		rand.Read(b[:])
		for i := range b {
			b[i] = codeAlphabet[int(b[i])%len(codeAlphabet)] // 32 symbols: no bias
		}
		code := s.mesh.ownPrefix() + string(b[:])
		if s.find(func(r *room) bool { return r.code == code }) == nil {
			return code
		}
	}
}

func (s *server) find(match func(*room) bool) *room {
	if i := slices.IndexFunc(s.rooms, match); i >= 0 {
		return s.rooms[i]
	}
	return nil
}

func (s *server) enter(c *session, body []byte, now time.Time) {
	byCode := body[0] == 1
	r := s.find(func(r *room) bool {
		if byCode {
			return r.code == string(body[1:])
		}
		return r.id == [8]byte(body[1:]) && (!r.private || r == c.room || r.asked)
	})
	if c.room != nil {
		if r == c.room {
			s.state(c)
		} else {
			s.fail(c, kindEnter, errInRoom)
		}
		return
	}
	if byCode {
		if to, ok := s.mesh.elsewhere(string(body[1:])); ok {
			s.out(packet(kindMoved, c.token[:], appendAddr(nil, to)), c.addr)
			return
		}
	}
	ip := c.addr.Addr()
	mine := &s.badCodes[s.slot(ip)]
	if byCode {
		mine.refill(now, 1.0/12, 5)
		s.allCodes.refill(now, allCodesRate, allCodesRate)
		if mine.tokens < 1 || s.allCodes.tokens < 1 {
			s.fail(c, kindEnter, errBadCodes)
			return
		}
	}
	switch {
	case r == nil:
		if byCode {
			mine.tokens--
			s.allCodes.tokens--
		}
		s.fail(c, kindEnter, errNoRoom)
	case r.edition != c.edition:
		s.fail(c, kindEnter, errEdition)
	case r.guest != nil || now.Before(r.banned[ip]):
		s.fail(c, kindEnter, errBusy)
	default:
		if r.slot++; r.slot == 0 {
			r.slot = 1
		}
		r.guest = c
		c.room, c.reason, r.owner.reason = r, whyNone, whyNone
		s.state(c)
		s.state(r.owner)
	}
}

func (s *server) kick(c *session, slot uint16, now time.Time) {
	var gone *session
	if r := c.room; r != nil && r.owner == c && r.guest != nil && r.slot == slot {
		gone = r.guest
		if r.banned == nil {
			r.banned = map[netip.Addr]time.Time{}
		}
		for ip, until := range r.banned {
			if !now.Before(until) {
				delete(r.banned, ip)
			}
		}
		r.banned[gone.addr.Addr()] = now.Add(kickBan)
		s.leave(gone, whyKicked)
	}
	s.state(c)
	s.state(gone)
}

// tick drops silent sessions and updates the output average. Call it about once a second.
func (s *server) tick(now time.Time) {
	for addr, c := range s.sessions {
		if now.Sub(c.seen) >= silence {
			peer := s.leave(c, whyPeerLost)
			delete(s.sessions, addr)
			if peer != nil && now.Sub(peer.seen) < silence {
				s.state(peer)
			}
		}
	}
	if d := now.Sub(s.lastTick).Seconds(); !s.lastTick.IsZero() && d > 0 {
		s.bps += (float64(s.sent*8)/d - s.bps) * min(1, d/5) // about a 5 s average
	}
	s.sent, s.lastTick = 0, now
	s.meshTick(now)
}
