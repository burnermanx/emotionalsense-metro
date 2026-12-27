package main

import (
	"bytes"
	"crypto/rand"
	"flag"
	"net"
	"net/netip"
	"testing"
	"time"
)

var (
	natRole   = flag.String("nat-role", "", "owner or guest, for TestNatPlayer (see lab/nat.sh)")
	natServer = flag.String("nat-server", "", "the server the player starts on")
	natEntry  = flag.String("nat-entry", "", "the entry a room may move to")
	natNotice = flag.String("nat-notice", "", "the room's notice")
	natExpect = flag.String("nat-expect", "direct", "direct or moved")
)

type natPacket struct {
	p    []byte
	from netip.AddrPort
}

// natPlayer is a player with one socket for every server.
type natPlayer struct {
	t    *testing.T
	conn *net.UDPConn
	in   chan natPacket
}

type natSession struct {
	server netip.AddrPort
	token  []byte
}

func (c *natPlayer) send(to netip.AddrPort, p []byte) { c.conn.WriteToUDPAddrPort(p, to) }

// wait calls resend every interval until got accepts a packet or the time is over.
func (c *natPlayer) wait(limit, interval time.Duration, resend func(), got func(kind byte, key, body []byte, from netip.AddrPort) bool) bool {
	end := time.After(limit)
	tick := time.NewTicker(interval)
	defer tick.Stop()
	resend()
	for {
		select {
		case <-end:
			return false
		case <-tick.C:
			resend()
		case in := <-c.in:
			if kind, key, body, ok := parse(in.p); ok && got(kind, key, body, in.from) {
				return true
			}
		}
	}
}

// on accepts a packet of a kind for a session.
func (s *natSession) on(kind byte, got func(body []byte) bool) func(byte, []byte, []byte, netip.AddrPort) bool {
	return func(k byte, key, body []byte, from netip.AddrPort) bool {
		return k == kind && from == s.server && bytes.Equal(key, s.token) && got(body)
	}
}

// open does HELLO and OPEN; also meet goes with every HELLO.
func (c *natPlayer) open(server netip.AddrPort, limit time.Duration, meet func()) *natSession {
	s := &natSession{server: server, token: make([]byte, keyLen)}
	rand.Read(s.token)
	var cookie []byte
	if !c.wait(limit, 500*time.Millisecond, func() {
		meet()
		c.send(server, packet(kindHello, s.token, make([]byte, 16)))
	}, s.on(kindChallenge, func(b []byte) bool { cookie = bytes.Clone(b); return true })) {
		return nil
	}
	var token []byte
	if !c.wait(5*time.Second, 500*time.Millisecond, func() { c.send(server, packet(kindOpen, s.token, append(cookie, 1))) },
		s.on(kindWelcome, func(b []byte) bool { token = bytes.Clone(b); return true })) {
		return nil
	}
	s.token = token
	return s
}

// enter repeats a HOST or ENTER until the STATE shows the role.
func (c *natPlayer) enter(s *natSession, limit time.Duration, kind byte, body []byte, role byte, also func()) (state []byte) {
	c.wait(limit, 500*time.Millisecond, func() {
		also()
		c.send(s.server, packet(kind, s.token, body))
	}, s.on(kindState, func(b []byte) bool {
		if b[2] != role {
			return false
		}
		state = bytes.Clone(b)
		return true
	}))
	return state
}

const natData = 100

// exchange sends and receives natData packets of DATA; the owner starts at the guest's first.
func (c *natPlayer) exchange(s *natSession, mine, theirs byte, started bool, seen map[byte]bool) {
	sent, after := 0, 0
	if !c.wait(20*time.Second, 10*time.Millisecond, func() {
		if started && sent < natData {
			c.send(s.server, packet(kindData, s.token, []byte{mine, byte(sent)}))
			sent++
		} else if started {
			after++
			if after%50 == 0 {
				c.send(s.server, packet(kindPing, s.token, nil))
			}
		}
	}, func(kind byte, key, body []byte, from netip.AddrPort) bool {
		if kind == kindData && from == s.server && bytes.Equal(key, s.token) && len(body) == 2 && body[0] == theirs {
			seen[body[1]], started = true, true
		}
		// a second more, so that the server passes the last ones on
		return len(seen) == natData && sent == natData && after > 100
	}) && (len(seen) != natData || sent != natData) {
		c.t.Fatalf("DATA: sent %d, received %d", sent, len(seen))
	}
}

// TestNatPlayer is one side of a match in the laboratory of lab/nat.sh, doing what PROTOCOL.md asks
// of the game.
func TestNatPlayer(t *testing.T) {
	if *natRole == "" {
		t.Skip("no -nat-role")
	}
	server := netip.MustParseAddrPort(*natServer)
	entry := netip.MustParseAddrPort(*natEntry)
	conn, err := net.ListenUDP("udp4", &net.UDPAddr{})
	if err != nil {
		t.Fatal(err)
	}
	defer conn.Close()
	c := &natPlayer{t, conn, make(chan natPacket, 1024)}
	go func() {
		b := make([]byte, 2048)
		for {
			n, from, err := conn.ReadFromUDPAddrPort(b)
			if err != nil {
				return
			}
			c.in <- natPacket{bytes.Clone(b[:n]), netip.AddrPortFrom(from.Addr().Unmap(), from.Port())}
		}
	}()
	s := c.open(server, 10*time.Second, func() {})
	if s == nil {
		t.Fatal("no session")
	}
	ping := func() { c.send(s.server, packet(kindPing, s.token, nil)) }
	notice := []byte(*natNotice)

	if *natRole == "owner" {
		st := c.enter(s, 10*time.Second, kindHost, append([]byte{0}, notice...), roleOwner, func() {})
		if st == nil {
			t.Fatal("no room")
		}
		t.Logf("code=%s", st[15:15+int(st[14])])
		id, result := bytes.Clone(st[6:14]), "direct"
		seen := map[byte]bool{}
		var to netip.AddrPort
		var ticket []byte
		if !c.wait(40*time.Second, 500*time.Millisecond, ping, func(kind byte, key, body []byte, from netip.AddrPort) bool {
			if from != s.server || !bytes.Equal(key, s.token) {
				return false
			}
			switch {
			case kind == kindData && len(body) == 2 && body[0] == 'g':
				seen[body[1]] = true
				return true
			case kind == kindMoved && len(body) == movedOwnerLen && readAddr(body) == entry:
				to, ticket = entry, bytes.Clone(body[addrLen:])
				return true
			}
			return false
		}) {
			t.Fatal("nobody came")
		}
		if ticket != nil {
			old := s
			if s = c.open(to, 10*time.Second, func() {}); s == nil {
				t.Fatal("no session on the entry")
			}
			body := append(append([]byte{optID}, ticket...), notice...)
			if c.enter(s, 10*time.Second, kindHost, body, roleOwner, func() {}) == nil {
				t.Fatal("no room on the entry")
			}
			c.send(old.server, packet(kindLeave, old.token, id))
			result = "moved"
			// wait for the guest there
			if !c.wait(30*time.Second, 500*time.Millisecond, ping, s.on(kindData, func(b []byte) bool {
				if len(b) == 2 && b[0] == 'g' {
					seen[b[1]] = true
					return true
				}
				return false
			})) {
				t.Fatal("the guest did not follow")
			}
		}
		c.exchange(s, 'o', 'g', true, seen)
		if result != *natExpect {
			t.Fatal(result, "instead of", *natExpect)
		}
		t.Log("result=" + result)
		return
	}

	var id []byte
	var room netip.AddrPort
	if !c.wait(20*time.Second, time.Second, func() { c.send(s.server, packet(kindList, s.token, []byte{0})) },
		s.on(kindRooms, func(b []byte) bool {
			for i, n := 4, int(b[3]); n > 0; n-- {
				length := int(b[i+14])
				if bytes.Equal(b[i+15:i+15+length], notice) {
					id, room = bytes.Clone(b[i:i+8]), readAddr(b[i+8:])
					return true
				}
				i += 15 + length
			}
			return false
		})) {
		t.Fatal("the room is not listed")
	}
	if room.Port() == 0 {
		room = s.server
	}
	ref := append([]byte{0}, id...)
	var last time.Time
	meet := func(ticket []byte) {
		if time.Since(last) >= time.Second {
			last = time.Now()
			c.send(s.server, packet(kindMeet, s.token, append(append(appendAddr(nil, room), ticket...), ref...)))
		}
	}
	result := "direct"
	there := c.open(room, 5*time.Second, func() { meet(make([]byte, ticketLen)) })
	if there == nil {
		result = "moved"
		ticket := make([]byte, ticketLen)
		rand.Read(ticket)
		if c.enter(s, 10*time.Second, kindEnter, append([]byte{0}, ticket...), roleGuest, func() { meet(ticket) }) == nil {
			t.Fatal("neither punched through nor moved")
		}
		there = s
	} else if c.enter(there, 10*time.Second, kindEnter, ref, roleGuest, ping) == nil {
		t.Fatal("could not enter")
	}
	c.exchange(there, 'g', 'o', true, map[byte]bool{})
	if result != *natExpect {
		t.Fatal(result, "instead of", *natExpect)
	}
	t.Log("result=" + result)
}
