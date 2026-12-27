package main

import (
	"bytes"
	"encoding/hex"
	"fmt"
	"io"
	"log"
	"net"
	"net/netip"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"sync/atomic"
	"syscall"
	"testing"
	"time"
)

// running starts serve with its monitor, as run() does.
func running(t *testing.T) (netip.AddrPort, *server, string) {
	t.Setenv("TMPDIR", t.TempDir())
	server, conn := startServer(t)
	s := socketServer(conn, 100, 16000)
	c := config{listen: server.String()}
	stop := s.monitor(c)
	done := make(chan error)
	go func() { done <- serve(conn, s) }()
	t.Cleanup(func() {
		conn.Close()
		if err := <-done; err != nil {
			t.Error(err)
		}
		stop()
	})
	path, err := socketPath(c.listen)
	if err != nil {
		t.Fatal(err)
	}
	return server, s, path
}

func fields(text string) map[string]string {
	m := map[string]string{}
	for l := range strings.Lines(text) {
		k, v, _ := strings.Cut(strings.TrimSuffix(l, "\n"), " ")
		m[k] = v
	}
	return m
}

// snapshot waits for one that has what ready wants.
func snapshot(t *testing.T, s *server, ready func(*stats) bool) *stats {
	for range 500 {
		if st := s.latest.Load(); ready(st) {
			return st
		}
		time.Sleep(10 * time.Millisecond)
	}
	t.Fatalf("no such snapshot: %+v", s.latest.Load())
	return nil
}

func TestStatus(t *testing.T) {
	server, s, path := running(t)
	if info, err := os.Stat(path); err != nil || info.Mode().Perm() != 0o600 || info.Mode().Type() != os.ModeSocket {
		t.Fatal(info, err)
	}
	a, b := dial(t, server), dial(t, server)
	match(a, b) // 6 packets in, 7 out
	data := packet(kindData, a.token, make([]byte, 100))
	for range 10 {
		a.write(data)
		b.expect(kindData)
	}
	a.ask(packet(kindEnter, a.token, []byte("\x01222222")), kindError)
	snapshot(t, s, func(st *stats) bool { return st.packets[0] == 17 })
	var out bytes.Buffer
	if code := status(path, &out, io.Discard); code != 0 {
		t.Fatal(code, out.String())
	}
	got := fields(out.String())
	// HELLO 40, OPEN 41, HOST 26, ENTER 33, DATA 124, ENTER by code 31, each plus 28
	in := 2*(40+41) + 26 + 33 + 10*124 + 31 + 17*28
	want := map[string]int{"sessions": 2, "rooms": 1, "rooms_limit": 100, "matches": 1, "refused_in_room": 1,
		"dropped_auth": 0, "packets_in": 17, "packets_out": 18, "bytes_in": in, "output_limit_bps": 16_000_000}
	for k, v := range want {
		if got[k] != strconv.Itoa(v) {
			t.Errorf("%s = %q, want %d", k, got[k], v)
		}
	}
	if !strings.HasPrefix(out.String(), "ok\n") || got["version"] != "dev" || got["memory_bytes"] == "0" || got["bytes_out"] == "0" {
		t.Error(out.String())
	}
}

func TestStatusStaleSocket(t *testing.T) {
	path := filepath.Join(t.TempDir(), "s.sock")
	if status(path, io.Discard, io.Discard) != 1 {
		t.Error("status with no server")
	}
	if err := os.WriteFile(path, []byte("left behind"), 0o666); err != nil {
		t.Fatal(err)
	}
	var latest atomic.Pointer[stats]
	latest.Store(&stats{at: time.Now()})
	l, err := serveStatus(path, &latest)
	if err != nil {
		t.Fatal(err)
	}
	defer l.Close()
	if status(path, io.Discard, io.Discard) != 0 {
		t.Error("status of a running server")
	}
	latest.Store(&stats{at: time.Now().Add(-staleAfter - time.Second)})
	var out bytes.Buffer
	if status(path, &out, io.Discard) != 1 || !strings.HasPrefix(out.String(), "stalled\n") {
		t.Error(out.String())
	}
}

func TestWatchdog(t *testing.T) {
	var latest atomic.Pointer[stats]
	at := time.Now()
	latest.Store(&stats{at: at})
	died := make(chan time.Duration, 1)
	go watch(&latest, 5*time.Millisecond, 50*time.Millisecond, func() { died <- time.Since(at) }, nil)
	select {
	case d := <-died:
		if d < 50*time.Millisecond {
			t.Error("died after", d)
		}
	case <-time.After(5 * time.Second):
		t.Error("a stalled loop was not noticed")
	}
}

// TestNothingLeaks plays a whole match and looks for anything that names a player in what the
// server shows.
func TestNothingLeaks(t *testing.T) {
	var logged bytes.Buffer
	log.SetOutput(&logged)
	defer log.SetOutput(os.Stderr)
	server, s, path := running(t)
	a, b := dial(t, server), dial(t, server)
	a.open()
	b.open()
	const notice = "secret-notice"
	room := readState(a.ask(packet(kindHost, a.token, append([]byte{1}, notice...)), kindState))
	b.ask(packet(kindEnter, b.token, []byte("\x01222222")), kindError)
	b.ask(packet(kindEnter, b.token, append([]byte{1}, room.code...)), kindState)
	a.expect(kindState)
	a.write(packet(kindData, a.token, []byte("secret-data")))
	b.expect(kindData)
	st := snapshot(t, s, func(st *stats) bool { return st.matches == 1 && st.refused[errNoRoom] == 1 })
	var out bytes.Buffer
	status(path, &out, &out)
	b.ask(packet(kindLeave, b.token, room.id[:]), kindState)
	a.expect(kindState)
	shown := logged.String() + st.line() + out.String() + exported(st)
	secrets := []string{"127.0.0.", server.String(), strconv.Itoa(a.conn.LocalAddr().(*net.UDPAddr).Port), room.code,
		notice, "secret-data"}
	for _, key := range [][]byte{a.token, b.token, room.id[:], nonceOf(1)} {
		secrets = append(secrets, string(key), hex.EncodeToString(key), fmt.Sprint(key))
	}
	for _, v := range secrets {
		if strings.Contains(shown, v) {
			t.Errorf("shown: %q in\n%s", v, shown)
		}
	}
}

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
