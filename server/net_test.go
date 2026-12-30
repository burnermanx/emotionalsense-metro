package main

import (
	"bytes"
	"net"
	"net/netip"
	"testing"
	"time"
)

type peer struct {
	t      testing.TB
	conn   *net.UDPConn
	server netip.AddrPort
	token  []byte
}

func startServer(t testing.TB) (netip.AddrPort, *net.UDPConn) {
	conn, err := listen("127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	return conn.LocalAddr().(*net.UDPAddr).AddrPort(), conn
}

func dial(t testing.TB, server netip.AddrPort) *peer {
	return dialFrom(t, server, net.IPv4(127, 0, 0, 1))
}

func dialFrom(t testing.TB, server netip.AddrPort, ip net.IP) *peer {
	conn, err := net.ListenUDP("udp4", &net.UDPAddr{IP: ip})
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { conn.Close() })
	conn.SetReadBuffer(1 << 20)
	conn.SetDeadline(time.Now().Add(60 * time.Second))
	return &peer{t: t, conn: conn, server: server}
}

func (c *peer) write(p []byte) {
	if _, err := c.conn.WriteToUDPAddrPort(p, c.server); err != nil {
		c.t.Error(err)
	}
}

func (c *peer) read(buf []byte) []byte {
	n, from, err := c.conn.ReadFromUDPAddrPort(buf)
	if err != nil || from.Port() != c.server.Port() || from.Addr().Unmap() != c.server.Addr().Unmap() {
		c.t.Fatal(from, err)
	}
	return buf[:n]
}

// ask sends a request and returns the reply, checking its type.
func (c *peer) ask(p []byte, kind byte) []byte {
	c.write(p)
	return c.expect(kind)
}

func (c *peer) expect(kind byte) []byte {
	r := c.read(make([]byte, 2048))
	if k, _, _, ok := parse(r); !ok || k != kind {
		c.t.Fatalf("want type %#x, got %x", kind, r)
	}
	return r
}

func (c *peer) open() {
	nonce := nonceOf(1)
	cookie := c.ask(packet(kindHello, nonce, make([]byte, 16)), kindChallenge)[headerLen:]
	c.token = c.ask(packet(kindOpen, nonce, append(cookie, 1)), kindWelcome)[headerLen:]
}

// match puts a and b in a room.
func match(a, b *peer) {
	a.open()
	b.open()
	state := a.ask(packet(kindHost, a.token, []byte{0, 'n'}), kindState)
	id := readState(state).id
	b.ask(packet(kindEnter, b.token, append([]byte{0}, id[:]...)), kindState)
	a.expect(kindState)
}

func TestMatchOverUDP(t *testing.T) {
	server, conn := startServer(t)
	done := make(chan error)
	go func() { done <- serve(conn, socketServer(conn, 100, 16000)) }()
	defer func() {
		conn.Close()
		if err := <-done; err != nil {
			t.Error(err)
		}
	}()
	a, b := dial(t, server), dial(t, server)
	match(a, b)

	const count = 1000
	payload := func(dir, i int) []byte { // 23 to 156 bytes, as the game's packets
		d := make([]byte, 23+(i*7+dir)%134)
		for j := range d {
			d[j] = byte(i + j*3 + dir)
		}
		return d
	}
	got := make(chan bool)
	for dir, p := range [][2]*peer{{a, b}, {b, a}} {
		from, to := p[0], p[1]
		go func() {
			tick := time.NewTicker(5 * time.Millisecond) // 200/s, under the limit
			defer tick.Stop()
			for i := range count {
				<-tick.C
				from.write(packet(kindData, from.token, payload(dir, i)))
			}
		}()
		go func() {
			defer func() { got <- true }()
			buf := make([]byte, 2048)
			for i := range count {
				n, src, err := to.conn.ReadFromUDPAddrPort(buf)
				// byte for byte what was sent, with the receiver's own token: nothing about the sender fits
				if want := packet(kindData, to.token, payload(dir, i)); err != nil || src.Port() != server.Port() || !bytes.Equal(buf[:n], want) {
					t.Errorf("direction %d, packet %d: %v %x", dir, i, err, buf[:n])
					return
				}
			}
		}()
	}
	<-got
	<-got
}
