// The entry test of a new server: "metro-server check". Black box: only packets, as PROTOCOL.md says.
package main

import (
	"bytes"
	"crypto/ed25519"
	"crypto/rand"
	"encoding/binary"
	"encoding/hex"
	"fmt"
	"io"
	"net"
	"net/netip"
	"time"
)

type natPacket struct {
	p    []byte
	from netip.AddrPort
}

// natPlayer is a player, or a made-up neighbour, with one socket for every server.
type natPlayer struct {
	conn *net.UDPConn
	in   chan natPacket
}

type natSession struct {
	server netip.AddrPort
	token  []byte
}

func newNatPlayer() (*natPlayer, error) {
	conn, err := net.ListenUDP("udp4", &net.UDPAddr{})
	if err != nil {
		return nil, err
	}
	c := &natPlayer{conn, make(chan natPacket, 1024)}
	go func() {
		b := make([]byte, 2048)
		for {
			n, from, err := conn.ReadFromUDPAddrPort(b)
			if err != nil {
				return
			}
			select {
			case c.in <- natPacket{bytes.Clone(b[:n]), netip.AddrPortFrom(from.Addr().Unmap(), from.Port())}:
			default: // nobody is reading: as good as lost
			}
		}
	}()
	return c, nil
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
	if !c.wait(limit, 500*time.Millisecond, func() { c.send(server, packet(kindOpen, s.token, append(cookie, 1))) },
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

// quietFor is how long a refusal is listened for.
const quietFor = 700 * time.Millisecond

type checker struct {
	out     io.Writer
	server  netip.AddrPort
	limit   time.Duration // for an answer that must come
	players []*natPlayer
	bad     int
	err     error
}

const (
	checkOK      = "ok"
	checkFail    = "FAIL"
	checkSkipped = "not checked"
)

func (k *checker) say(state, what string) {
	if state != checkOK {
		k.bad++
	}
	fmt.Fprintf(k.out, "%-11s  %s\n", state, what)
}

func (k *checker) item(ok bool, what string) {
	if ok {
		k.say(checkOK, what)
	} else {
		k.say(checkFail, what)
	}
}

func (k *checker) socket() *natPlayer {
	c, err := newNatPlayer()
	if err != nil {
		k.err = err
		c = &natPlayer{conn: &net.UDPConn{}, in: make(chan natPacket)} // nothing comes: every item fails
	}
	k.players = append(k.players, c)
	return c
}

// ask sends p until something comes back from the server, within limit.
func (k *checker) ask(c *natPlayer, p []byte, limit time.Duration) []byte {
	end := time.After(limit)
	tick := time.NewTicker(limit/3 + time.Millisecond)
	defer tick.Stop()
	c.send(k.server, p)
	for {
		select {
		case <-end:
			return nil
		case <-tick.C:
			c.send(k.server, p)
		case in := <-c.in:
			if in.from == k.server {
				return in.p
			}
		}
	}
}

// drain throws away what is queued, so that a later silence means something.
func (c *natPlayer) drain() {
	for {
		select {
		case <-c.in:
		case <-time.After(100 * time.Millisecond):
			return
		}
	}
}

// rooms reads every page of the list: the notices of the listed rooms and their ids and addresses.
func (k *checker) rooms(c *natPlayer, s *natSession) (map[string]listing, bool) {
	all := map[string]listing{}
	for page, total := 0, 1; page*pageRooms < total && page < 256; page++ {
		if !c.wait(k.limit, time.Second, func() { c.send(s.server, packet(kindList, s.token, []byte{byte(page)})) },
			s.on(kindRooms, func(b []byte) bool {
				if int(b[0]) != page {
					return false
				}
				total = int(binary.LittleEndian.Uint16(b[1:]))
				for i, n := 4, int(b[3]); n > 0 && len(b) >= i+15 && len(b) >= i+15+int(b[i+14]); n-- {
					end := i + 15 + int(b[i+14])
					all[string(b[i+15:end])] = listing{id: [8]byte(b[i:]), addr: readAddr(b[i+8:])}
					i = end
				}
				return true
			})) {
			return all, false
		}
	}
	return all, true
}

// protocol: the handshake and what gets no answer.
func (k *checker) protocol() bool {
	c := k.socket()
	s := c.open(k.server, k.limit, func() {})
	ok := s != nil && c.wait(k.limit, 500*time.Millisecond, func() { c.send(k.server, packet(kindPing, s.token, nil)) },
		s.on(kindState, func([]byte) bool { return true }))
	k.item(ok, "HELLO, OPEN and PING are answered")
	if !ok {
		return false
	}
	nonce := make([]byte, keyLen)
	rand.Read(nonce)
	hello := packet(kindHello, nonce, make([]byte, 16))
	future := packet(kindHello, nonce, make([]byte, 2))
	future[4] = protoVersion + 1
	d := k.socket()
	r := k.ask(d, future, k.limit)
	k.item(len(r) > 5 && r[5] == kindVersion, "another protocol version is answered with VERSION")
	d = k.socket()
	challenge := k.ask(d, hello, k.limit)
	short := packet(kindHello, nonce, nil)
	short[4] = protoVersion + 1
	k.item(len(r) <= len(future) && len(challenge) > 0 && len(challenge) <= len(hello) && k.ask(k.socket(), short, quietFor) == nil,
		"no answer to an unproven address is larger than the request")
	c.drain()
	wrong := bytes.Clone(s.token)
	wrong[0] ^= 1
	quiet := true
	for _, p := range [][]byte{
		packet(kindOpen, nonce, append(make([]byte, keyLen), 1)), // a made-up cookie
		packet(kindPing, wrong, nil),
		packet(kindPing, s.token, []byte{0}), // a wrong size
		packet(0x7f, s.token, nil),
		packet(kindWelcome, s.token, make([]byte, 16)), // a server's type
	} {
		quiet = k.ask(c, p, quietFor) == nil && quiet
	}
	k.item(quiet, "a wrong cookie, token, size or type gets no answer")
	return true
}

// match: rooms, codes and what passes between two players.
func (k *checker) match() {
	a, b, x := k.socket(), k.socket(), k.socket()
	sa, sb, sx := a.open(k.server, k.limit, func() {}), b.open(k.server, k.limit, func() {}), x.open(k.server, k.limit, func() {})
	if sa == nil || sb == nil || sx == nil {
		k.say(checkFail, "three players open sessions")
		return
	}
	var r [8]byte
	rand.Read(r[:])
	public, private := fmt.Sprintf("check public %x", r), fmt.Sprintf("check private %x", r)
	nothing := func() {}
	refused := func(c *natPlayer, s *natSession, body []byte, reasons ...byte) bool {
		return c.wait(k.limit, 500*time.Millisecond, func() { c.send(s.server, packet(kindEnter, s.token, body)) },
			s.on(kindError, func(e []byte) bool { return e[0] == kindEnter && bytes.IndexByte(reasons, e[1]) >= 0 }))
	}

	// the private room
	st := a.enter(sa, k.limit, kindHost, append([]byte{optPrivate}, private...), roleOwner, nothing)
	if st == nil {
		k.say(checkFail, "a player opens a room")
		return
	}
	id, code := bytes.Clone(st[6:14]), bytes.Clone(st[15:15+int(st[14])])
	seen, listed := k.rooms(b, sb)
	_, found := seen[private]
	wrong := bytes.Clone(code) // the last symbol is the room's own
	if wrong[len(wrong)-1] = '2'; code[len(code)-1] == '2' {
		wrong[len(wrong)-1] = '3'
	}
	b.drain()
	badCode := refused(b, sb, append([]byte{1}, wrong...), errNoRoom, errBadCodes)
	// the id last: a server that takes it would leave the player in a room
	byID := refused(b, sb, append([]byte{0}, id...), errNoRoom)
	byCode := byID && b.enter(sb, k.limit, kindEnter, append([]byte{1}, code...), roleGuest, nothing) != nil
	k.item(listed && !found && byCode, "a private room is not listed, and is entered by its code only")
	k.item(badCode, "a wrong code is refused")
	b.wait(k.limit, 500*time.Millisecond, func() { b.send(sb.server, packet(kindLeave, sb.token, id)) },
		sb.on(kindState, func(s []byte) bool { return s[2] == roleNone }))
	a.wait(k.limit, 500*time.Millisecond, func() { a.send(sa.server, packet(kindLeave, sa.token, id)) },
		sa.on(kindState, func(s []byte) bool { return s[2] == roleNone }))

	// the public one
	a.drain()
	if st = a.enter(sa, k.limit, kindHost, append([]byte{0}, public...), roleOwner, nothing); st == nil {
		k.say(checkFail, "a player opens a second room")
		return
	}
	id = bytes.Clone(st[6:14])
	seen, _ = k.rooms(b, sb)
	room, found := seen[public]
	b.drain()
	entered := found && room.addr.Port() == 0 &&
		b.enter(sb, k.limit, kindEnter, append([]byte{0}, id...), roleGuest, nothing) != nil
	k.item(entered, "a public room is listed and entered")
	if !entered {
		return
	}
	k.item(refused(x, sx, append([]byte{0}, id...), errBusy), "a third player is refused")

	// DATA
	passes := func(from *natPlayer, fs *natSession, to *natPlayer, ts *natSession) bool {
		body := make([]byte, maxData)
		rand.Read(body)
		return to.wait(k.limit, 200*time.Millisecond, func() { from.send(fs.server, packet(kindData, fs.token, body)) },
			ts.on(kindData, func(got []byte) bool { return bytes.Equal(got, body) }))
	}
	k.item(passes(a, sa, b, sb) && passes(b, sb, a, sa), "DATA arrives unchanged, both ways")
	a.drain()
	b.drain()
	for range 3 {
		x.send(k.server, packet(kindData, sx.token, []byte("outsider")))
		x.send(k.server, packet(kindData, sa.token, []byte("outsider"))) // the owner's token from elsewhere
	}
	outsider := func(c *natPlayer, s *natSession) bool {
		return c.wait(quietFor, quietFor, nothing, s.on(kindData, func(got []byte) bool { return string(got) == "outsider" }))
	}
	k.item(!outsider(a, sa) && !outsider(b, sb), "DATA from whoever is not in the room goes nowhere")

	// LEAVE before KICK: a kick keeps the whole address out for a while, and the players share it
	a.drain()
	left := b.wait(k.limit, time.Hour, func() { b.send(sb.server, packet(kindLeave, sb.token, id)) },
		sb.on(kindState, func(s []byte) bool { return s[2] == roleNone })) &&
		a.wait(k.limit, 500*time.Millisecond, func() { a.send(sa.server, packet(kindPing, sa.token, nil)) },
			sa.on(kindState, func(s []byte) bool { return s[2] == roleOwner && s[3] == whyPeerLeft }))
	k.item(left, "LEAVE tells the other player")
	var slot []byte
	if x.enter(sx, k.limit, kindEnter, append([]byte{0}, id...), roleGuest, nothing) != nil {
		a.drain()
		a.wait(k.limit, 500*time.Millisecond, func() { a.send(sa.server, packet(kindPing, sa.token, nil)) },
			sa.on(kindState, func(s []byte) bool { slot = bytes.Clone(s[4:6]); return true }))
	}
	x.drain()
	kicked := slot != nil && x.wait(k.limit, 500*time.Millisecond, func() { a.send(sa.server, packet(kindKick, sa.token, slot)) },
		sx.on(kindState, func(s []byte) bool { return s[2] == roleNone && s[3] == whyKicked }))
	k.item(kicked, "KICK tells the removed player")
	a.send(sa.server, packet(kindLeave, sa.token, id))
}

// mesh: this program as a neighbour, with the key of this machine.
func (k *checker) mesh(key ed25519.PublicKey, priv ed25519.PrivateKey) {
	const (
		peerOK   = "PEER is answered with the key given"
		version  = "its mesh version is accepted"
		signs    = "it signs its ANNOUNCE"
		lists    = "a room announced to it is in its list"
		stranger = "a PEER with a key that is not approved is refused"
		badPeer  = "a PEER with a wrong signature is refused"
		badNews  = "an ANNOUNCE with a wrong signature or a repeated number is ignored"
	)
	skip := func(why string, what ...string) {
		for _, w := range what {
			k.say(checkSkipped, w+": "+why)
		}
	}
	// dial does HELLO and PEER from a new socket; the PEER_OK body, or nil.
	dial := func(c *natPlayer, who ed25519.PrivateKey, spoil bool, limit time.Duration) (nonce, ok []byte) {
		nonce = make([]byte, keyLen)
		rand.Read(nonce)
		var cookie []byte
		if !c.wait(k.limit, 500*time.Millisecond, func() { c.send(k.server, packet(kindHello, nonce, make([]byte, 16))) },
			func(kind byte, key, body []byte, from netip.AddrPort) bool {
				if kind != kindChallenge || from != k.server || !bytes.Equal(key, nonce) {
					return false
				}
				cookie = bytes.Clone(body)
				return true
			}) {
			return nonce, nil
		}
		p := peerPacket(nonce, cookie, who, meshVersion)
		if spoil {
			p[len(p)-1] ^= 1
		}
		c.wait(limit, 500*time.Millisecond, func() { c.send(k.server, p) }, func(kind byte, got, body []byte, from netip.AddrPort) bool {
			if kind != kindPeerOK || from != k.server || !bytes.Equal(got, nonce) {
				return false
			}
			ok = bytes.Clone(body)
			return true
		})
		return nonce, ok
	}
	me := k.socket()
	nonce, ok := dial(me, priv, false, k.limit)
	if ok == nil {
		skip("no PEER_OK; this machine's key has to be in the server's METRO_TRUST, and its mesh on",
			peerOK, version, signs, lists, stranger, badPeer, badNews)
		return
	}
	given := bytes.Equal(ok[:ed25519.PublicKeySize], key)
	k.item(given, peerOK)
	theirs := binary.LittleEndian.Uint16(ok[ed25519.PublicKeySize+addrLen:])
	d := int(theirs) - meshVersion
	accepted := d >= -versionWindow && d <= versionWindow
	k.item(accepted, fmt.Sprintf("%s (it says %d, this program is %d)", version, theirs, meshVersion))

	_, other, _ := ed25519.GenerateKey(rand.Reader)
	_, got := dial(k.socket(), other, false, quietFor*2)
	k.item(got == nil, stranger)
	_, got = dial(k.socket(), priv, true, quietFor*2)
	k.item(got == nil, badPeer)

	if !given || !accepted {
		skip("the handshake failed", signs, lists, badNews)
		return
	}
	signed := false // over the whole datagram, so not through wait()
	for end := time.After(k.limit); !signed; {
		select {
		case in := <-me.in:
			kind, got, _, valid := parse(in.p)
			signed = valid && kind == kindAnnounce && in.from == k.server && bytes.Equal(got, nonce) &&
				verifySigned(in.p, key, priv.Public().(ed25519.PublicKey))
			continue
		case <-end:
		}
		break
	}
	k.item(signed, signs)

	c := k.socket()
	cs := c.open(k.server, k.limit, func() {})
	if cs == nil {
		skip("no session", lists, badNews)
		return
	}
	room := func() (remote, string) {
		var r remote
		rand.Read(r.id[:])
		r.edition, r.notice = 1, []byte(fmt.Sprintf("check announced %x", r.id))
		return r, string(r.notice)
	}
	announce := func(number uint32, r remote) []byte {
		return signedPacket(kindAnnounce, nonce, number, announceList(false, []remote{r}), priv, key)
	}
	good, name := room()
	var number uint32
	listed := false
	for range 3 {
		number++
		me.send(k.server, announce(number, good))
		time.Sleep(200 * time.Millisecond)
		seen, _ := k.rooms(c, cs)
		if l, found := seen[name]; found && l.id == good.id && l.addr.Port() != 0 {
			listed = true
			break
		}
	}
	k.item(listed, lists)
	if !listed {
		skip("its list does not take rooms from here", badNews)
		return
	}
	forged, forgedName := room()
	replayed, replayedName := room()
	p := announce(number+1, forged)
	p[len(p)-1] ^= 1
	me.send(k.server, p)
	me.send(k.server, announce(number, replayed))
	time.Sleep(quietFor)
	seen, all := k.rooms(c, cs)
	_, f := seen[forgedName]
	_, r := seen[replayedName]
	k.item(all && !f && !r, badNews)
}

// runCheck tests the server at address, which says its key is keyHex. 0 only if every item is ok.
func runCheck(address, keyHex string, priv ed25519.PrivateKey, limit time.Duration, out io.Writer) (int, error) {
	a, err := net.ResolveUDPAddr("udp4", address)
	if err != nil {
		return 2, err
	}
	key, err := hex.DecodeString(keyHex)
	if err != nil || len(key) != ed25519.PublicKeySize {
		return 2, fmt.Errorf("%q is not a key of 64 hex digits", keyHex)
	}
	to := a.AddrPort()
	k := &checker{out: out, server: netip.AddrPortFrom(to.Addr().Unmap(), to.Port()), limit: limit}
	defer func() {
		for _, c := range k.players {
			c.conn.Close()
		}
	}()
	fmt.Fprintf(out, "this machine's key: %x\n", priv.Public())
	if k.protocol() {
		k.match()
		k.mesh(key, priv)
	}
	if k.err != nil {
		return 2, k.err
	}
	if k.bad > 0 {
		fmt.Fprintf(out, "not passed: %d\n", k.bad)
		return 1, nil
	}
	fmt.Fprintln(out, "passed")
	return 0, nil
}
