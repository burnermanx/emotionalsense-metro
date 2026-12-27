package main

import (
	"net"
	"os"
	"syscall"
	"testing"
	"time"
)

func TestLateOpen(t *testing.T) {
	h := newHarness(t)
	from := addr(1, 1000)
	a := h.open(from, 1) // nonce 1
	out := h.openRaw(from, nonceOf(2), 1)
	if len(out) != 1 || out[0].p[5] != kindWelcome {
		t.Fatal(out)
	}
	b := &client{h, from, out[0].p[headerLen:]}
	b.send(kindHost, 0, 'n')
	auth := h.s.drops.auth
	if out := h.openRaw(from, nonceOf(1), 1); len(out) != 0 {
		t.Errorf("late OPEN answered: %v", out)
	}
	if c := h.s.sessions[from]; string(c.token[:]) != string(b.token) || c.room == nil || len(h.s.rooms) != 1 || h.s.drops.auth != auth+1 {
		t.Error("the late OPEN ended the new session")
	}
	if out := h.openRaw(from, nonceOf(3), 1); len(out) != 1 || out[0].p[5] != kindWelcome || string(out[0].p[headerLen:]) == string(a.token) {
		t.Errorf("a new nonce no longer replaces: %v", out)
	}
}

func TestTooBig(t *testing.T) {
	err := &net.OpError{Op: "read", Err: os.NewSyscallError("wsarecvfrom", syscall.Errno(10040))}
	if !tooBig(err) || tooBig(net.ErrClosed) || tooBig(os.ErrDeadlineExceeded) {
		t.Error("tooBig")
	}
}

// TestOversized proves the server outlives more oversized datagrams than maxErrors. It only tells
// something new on Windows, where each one is a read error.
func TestOversized(t *testing.T) {
	server, conn := startServer(t)
	s := socketServer(conn, 100, 16000)
	done := make(chan error)
	go func() { done <- serve(conn, s) }()
	c := dial(t, server)
	big := make([]byte, 2000)
	for i := range 1100 {
		c.write(big)
		if i%50 == 49 {
			time.Sleep(5 * time.Millisecond) // let the socket buffer drain
		}
	}
	c.ask(packet(kindHello, nonceOf(1), make([]byte, 16)), kindChallenge)
	conn.Close()
	if err := <-done; err != nil {
		t.Fatal(err)
	}
	if s.drops.malformed <= maxErrors {
		t.Errorf("only %d arrived", s.drops.malformed)
	}
}
