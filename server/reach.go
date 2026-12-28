// Whether players can reach this server: a knock from outside tells, and what the router and the
// neighbours say explains it. See "Reaching a closed server" in PROTOCOL.md. Owned by the server's
// goroutine, like the mesh.
package main

import (
	"bytes"
	"crypto/rand"
	"log"
	"net/netip"
	"time"
)

const (
	checkHold  = 10 * time.Second // at most this long only the entries are dialled
	entryEvery = 2 * time.Second  // one entry at a time meanwhile
	peersWait  = 3 * time.Second  // for the list of the neighbour that will ask
	checkAgain = time.Second      // the CHECK is repeated once
	checkGive  = 2 * time.Second  // and this candidate is silent
	candidates = 3
)

const (
	portUnknown = "unknown"
	portOpen    = "open"
	portClosed  = "closed"
)

// reach is the check in progress and its result.
type reach struct {
	port    string // empty: not decided
	had     bool   // there has been a neighbour
	since   time.Time
	nextHop time.Time // the next entry dial while holding

	via        netip.AddrPort // the neighbour that passes the CHECK on
	viaAt      time.Time
	candidates []netip.AddrPort
	at         int
	nonce      [keyLen]byte
	asked      time.Time // zero: nothing asked of candidates[at]
	repeated   bool
	said       string
	ip         netip.Addr // what most neighbours say this server's address is
}

func (r *reach) state() string {
	if r.port == "" {
		return portUnknown
	}
	return r.port
}

// holding keeps the dials to the list's entries, so that the candidates are servers never written
// to: a router that saw us write to them would let their answer in.
func (r *reach) holding(now time.Time) bool { return r.port == "" && now.Sub(r.since) < checkHold }

func (s *server) decide(port string) {
	s.mesh.reach.port = port
	if port == portClosed { // tell the neighbours at once
		for _, n := range s.mesh.nodes {
			n.nextAnnounce = time.Time{}
		}
	}
}

func (s *server) reachTick(now time.Time) {
	m := s.mesh
	r := &m.reach
	if r.since.IsZero() {
		r.since = now
	}
	active := m.active()
	if len(active) == 0 {
		if r.had { // everything was lost: maybe this connection changed
			*r = reach{since: now, said: r.said}
			select {
			case s.poke <- struct{}{}:
			default:
			}
		}
		return
	}
	r.had = true
	// The address changed. The neighbours at the old one rarely all go silent at once, so that alone
	// would not be noticed: forget them, and check again with the ones that see the new address.
	if ip, majority, _ := seen(m, netip.AddrPort.Addr); majority {
		if r.ip.IsValid() && ip != r.ip {
			for _, n := range active {
				if n.seenAs.Addr() != ip {
					n.seen = time.Time{}
				}
			}
			*r = reach{since: now, said: r.said, ip: ip}
			select {
			case s.poke <- struct{}{}:
			default:
			}
			return
		}
		r.ip = ip
	}
	if r.port != "" {
		s.explain()
		return
	}
	via := m.node(r.via)
	if via == nil || !via.active {
		via = active[0]
		r.via, r.viaAt, r.candidates, r.at, r.asked = via.addr, now, nil, 0, time.Time{}
	}
	if r.candidates == nil {
		if via.peersAt.IsZero() && now.Sub(r.viaAt) < peersWait {
			return
		}
		var dialled []netip.AddrPort
		for _, a := range via.peers {
			if a.Addr() == via.addr.Addr() || !m.usable(a) {
				continue
			}
			if d := m.dial(a); d != nil && d.tries > 0 || m.node(a) != nil {
				dialled = append(dialled, a)
			} else {
				r.candidates = append(r.candidates, a)
			}
		}
		r.candidates = append(r.candidates, dialled...)
		r.candidates = r.candidates[:min(len(r.candidates), candidates)]
		if len(r.candidates) == 0 {
			s.decide(portUnknown)
			s.explain()
			return
		}
	}
	if !r.asked.IsZero() && now.Sub(r.asked) >= checkGive {
		r.at, r.asked = r.at+1, time.Time{}
	}
	switch {
	case r.at >= len(r.candidates):
		s.decide(portClosed)
		s.explain()
		return
	case r.asked.IsZero():
		rand.Read(r.nonce[:])
		r.asked, r.repeated = now, false
	case !r.repeated && now.Sub(r.asked) >= checkAgain:
		r.repeated = true
	default:
		return
	}
	s.check(via, checkAsk, r.candidates[r.at], r.nonce[:])
}

func (s *server) check(to *node, step byte, addr netip.AddrPort, nonce []byte) {
	m := s.mesh
	m.number++
	list := append(appendAddr([]byte{step}, addr), nonce...)
	s.out(signedPacket(kindCheck, to.nonces[to.latest][:], m.number, list, m.priv, to.key), to.addr)
}

// meshCheck passes on the question of an active neighbour, or knocks for one.
func (s *server) meshCheck(n *node, list []byte, now time.Time) {
	m := s.mesh
	step, addr, nonce := list[0], readAddr(list[1:]), list[1+addrLen:]
	if step == checkAsk {
		c := m.node(addr)
		if c != nil && c != n && c.active && c.addr.Addr() != n.addr.Addr() && n.checks.take(now, 1, 3, 1) {
			s.check(c, checkKnock, n.addr, nonce) // the address as seen here, not as the asker says
		}
	} else if m.usable(addr) {
		s.sendKnock(s.knock, nonce, addr, now)
	}
}

// sendKnock is the only packet sent to whoever has no session and is not a neighbour.
func (s *server) sendKnock(send func([]byte, netip.AddrPort), nonce []byte, to netip.AddrPort, now time.Time) {
	if !s.knocks.take(now, 5, 5, 1) {
		return
	}
	p := packet(kindKnock, nonce, nil)
	s.sent += len(p) + udpOverhead
	s.packets[1]++
	s.octets[1] += uint64(len(p) + udpOverhead)
	send(p, to)
}

// knocked is the answer to the check: it came from a port nothing here ever wrote to.
func (s *server) knocked(nonce []byte, from netip.AddrPort) {
	r := &s.mesh.reach
	if r.port == "" && !r.asked.IsZero() && bytes.Equal(nonce, r.nonce[:]) && from.Addr() == r.candidates[r.at].Addr() {
		s.decide(portOpen)
		s.explain()
	}
}

func (s *server) routed() routerState {
	if s.router != nil {
		if rs := s.router.Load(); rs != nil {
			return *rs
		}
	}
	return routerState{state: "off"}
}

// seen is what most neighbours say this server's address is, and how many said anything.
func seen[T comparable](m *mesh, part func(netip.AddrPort) T) (most T, majority bool, of int) {
	count := map[T]int{}
	for _, n := range m.active() {
		if n.seenAs.Port() != 0 {
			count[part(n.seenAs)]++
			of++
		}
	}
	for v, c := range count {
		if 2*c > of {
			return v, true, of
		}
	}
	return most, false, of
}

// cgnat: the router's internet address is not one the internet sees.
func (s *server) cgnat() string {
	rs := s.routed()
	switch ip := rs.external; {
	case rs.state == "direct":
		return "no"
	case !ip.IsValid():
		return portUnknown
	case ip.IsUnspecified() || !allowed(netip.AddrPortFrom(ip, fallbackPort), false):
		return "yes"
	case s.mesh != nil:
		if most, majority, _ := seen(s.mesh, netip.AddrPort.Addr); majority && most != ip {
			return "yes"
		}
	}
	return "no"
}

// punch: hole punching works when the router uses the same port towards every destination.
func (s *server) punch() string {
	if s.mesh == nil {
		return portUnknown
	}
	switch _, majority, of := seen(s.mesh, netip.AddrPort.Port); {
	case of < 2:
		return portUnknown
	case majority:
		return "yes"
	}
	return "no"
}

// explain logs what the check came to, once for each different answer. No address is logged.
func (s *server) explain() {
	r := &s.mesh.reach
	var text string
	switch {
	case r.port == portOpen:
		text = "open: players reach this server"
	case r.port == portUnknown:
		text = "not checked: there is no third server to knock from outside"
	case s.cgnat() == "yes":
		text = "closed, and the provider keeps this connection behind its own router (CGNAT): opening a port " +
			"here does not help, ask the provider for a public IP address"
		switch s.punch() {
		case "yes":
			text += ". Players can still get in by hole punching"
		case "no":
			text += ". Hole punching does not work here either: rooms move to another server"
		}
	default:
		text = "closed: in the router, forward this UDP port to this machine and restart the server"
	}
	if text != r.said {
		r.said = text
		log.Printf("port %d %s", s.port, text)
	}
}

// meet asks a neighbour to knock on this player's address, so that the player can reach it.
func (s *server) meet(c *session, body []byte, now time.Time) {
	var h *node
	if s.mesh != nil {
		h = s.mesh.node(readAddr(body))
	}
	if h == nil || !h.active {
		s.fail(c, kindMeet, errNoRoom)
		return
	}
	// per player before per neighbour, or one player's repeats use up everybody's share
	if !s.meets[s.slot(c.addr.Addr())].take(now, 2, 4, 1) || !h.intros.take(now, 5, 5, 1) {
		s.drops.rate++
		return
	}
	m := s.mesh
	m.number++
	list := append(appendAddr(nil, c.addr), body[addrLen:]...) // the player, the ticket, the room
	s.out(signedPacket(kindIntro, h.nonces[h.latest][:], m.number, list, m.priv, h.key), h.addr)
}

// meshIntro opens this server's router to a player of a neighbour. With a ticket, the player could
// not get in: unless the port is known to be open, the room's owner is told to take it to the
// neighbour, and only to one of the list's entries, or any server could pull players to itself.
func (s *server) meshIntro(n *node, list []byte, now time.Time) {
	m := s.mesh
	player, ticket, ref := readAddr(list), list[addrLen:addrLen+ticketLen], list[addrLen+ticketLen:]
	if !m.usable(player) {
		return
	}
	var r *room
	if ref[0] == 1 {
		// by the player's address: one wrong player does not silence the neighbour's others
		mine := &s.badCodes[s.slot(player.Addr())]
		mine.refill(now, 1.0/12, 5)
		s.allCodes.refill(now, allCodesRate, allCodesRate)
		if mine.tokens < 1 || s.allCodes.tokens < 1 { // silence even for a right code, so that guessing learns nothing
			return
		}
		if r = s.find(func(r *room) bool { return r.code == string(ref[1:]) }); r == nil {
			mine.tokens--
			s.allCodes.tokens--
		}
	} else {
		r = s.find(func(r *room) bool { return r.id == [8]byte(ref[1:]) && !r.private })
	}
	if r == nil || r.guest != nil || now.Before(r.banned[player.Addr()]) {
		return
	}
	s.sendKnock(s.send, make([]byte, keyLen), player, now) // from the main port: the player writes to it
	if [ticketLen]byte(ticket) != ([ticketLen]byte{}) && m.reach.port != portOpen && n.entry {
		s.out(packet(kindMoved, r.owner.token[:], append(appendAddr(nil, n.addr), ticket...)), r.owner.addr)
	}
}
