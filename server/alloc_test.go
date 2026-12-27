//go:build !race

package main

import (
	"testing"
	"time"
)

func TestSocketRelayNoAlloc(t *testing.T) {
	server, conn := startServer(t)
	defer conn.Close()
	conn.SetReadDeadline(time.Now().Add(30 * time.Second))
	s := socketServer(conn, 100, 16000)
	a, b := dial(t, server), dial(t, server)
	// drive the server's side by hand while the clients set up
	stop, stopped := make(chan bool), make(chan bool)
	buf := make([]byte, readBuffer)
	go func() {
		for range 6 { // HELLO, OPEN, HELLO, OPEN, HOST, ENTER
			if err := s.receive(conn, buf); err != nil {
				t.Error(err)
			}
		}
		stopped <- true
	}()
	go func() { match(a, b); stop <- true }()
	<-stopped
	<-stop

	p, in := packet(kindData, a.token, make([]byte, 100)), make([]byte, 2048)
	relayed := 0
	if n := testing.AllocsPerRun(200, func() {
		a.conn.WriteToUDPAddrPort(p, server)
		if s.receive(conn, buf) != nil {
			return
		}
		if n, _, err := b.conn.ReadFromUDPAddrPort(in); err == nil && n == len(p) {
			relayed++
		}
	}); n != 0 || relayed != 201 {
		t.Errorf("%v allocations, %d relayed", n, relayed)
	}
}
