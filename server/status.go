// "metro-server status": the last snapshot over a unix socket, and the watchdog over the loop.
package main

import (
	"errors"
	"fmt"
	"io"
	"log"
	"net"
	"os"
	"path/filepath"
	"strings"
	"sync/atomic"
	"time"
)

const (
	staleAfter = 5 * time.Second  // status says "stalled"
	deadAfter  = 30 * time.Second // the watchdog ends the program, so that it is started again
)

// socketPath is one per listening address, so two servers on one machine do not collide.
func socketPath(listen string) (string, error) {
	ip, port, err := net.SplitHostPort(listen)
	if err != nil {
		return "", fmt.Errorf("METRO_LISTEN=%q: %w", listen, err)
	}
	if ip == "" {
		ip = "0.0.0.0"
	}
	return filepath.Join(os.TempDir(), "metro-server-"+ip+"-"+port+".sock"), nil
}

func statusText(st *stats, now time.Time) string {
	var b strings.Builder
	if now.Sub(st.at) > staleAfter {
		b.WriteString("stalled\n")
	} else {
		b.WriteString("ok\n")
	}
	line := func(name string, v any) { fmt.Fprintln(&b, name, v) }
	line("sessions", st.sessions)
	line("rooms", st.rooms)
	line("rooms_limit", st.maxRooms)
	line("matches", st.matches)
	line("mesh_servers", st.meshServers)
	line("mesh_rooms", st.meshRooms)
	line("port", st.port)
	line("router", st.router)
	line("cgnat", st.cgnat)
	line("punch", st.punch)
	line("output_bps", int64(st.output))
	line("output_limit_bps", int64(st.maxKbps)*1000)
	for _, c := range st.drops.counts() {
		line("dropped_"+c.name, c.n)
	}
	for _, c := range refusedCounts(st.refused) {
		line("refused_"+c.name, c.n)
	}
	line("packets_in", st.packets[0])
	line("packets_out", st.packets[1])
	line("bytes_in", st.octets[0])
	line("bytes_out", st.octets[1])
	line("memory_bytes", st.memory)
	line("goroutines", st.goroutines)
	line("uptime", now.Sub(st.started).Truncate(time.Second))
	line("version", version)
	line("mesh_version", st.meshVersion)
	line("key", st.key)
	line("approved", st.approved)
	return b.String()
}

// serveStatus writes the text to whoever connects and reads nothing from them. The caller owns the
// UDP port of this path, so a socket left there is stale.
func serveStatus(path string, latest *atomic.Pointer[stats]) (net.Listener, error) {
	os.Remove(path)
	l, err := net.Listen("unix", path)
	if err != nil {
		return nil, err
	}
	if err := os.Chmod(path, 0o600); err != nil {
		l.Close()
		return nil, err
	}
	go func() {
		for {
			c, err := l.Accept()
			if errors.Is(err, net.ErrClosed) {
				return
			}
			if err != nil {
				time.Sleep(time.Second)
				continue
			}
			c.SetDeadline(time.Now().Add(time.Second))
			io.WriteString(c, statusText(latest.Load(), time.Now()))
			c.Close()
		}
	}()
	return l, nil
}

// status is the client: it prints the server's text and returns the exit status.
func status(path string, out, errOut io.Writer) int {
	c, err := net.DialTimeout("unix", path, time.Second)
	if err != nil {
		fmt.Fprintln(errOut, "no server:", err)
		return 1
	}
	defer c.Close()
	c.SetDeadline(time.Now().Add(2 * time.Second))
	text, err := io.ReadAll(io.LimitReader(c, 64<<10))
	out.Write(text)
	if err != nil || !strings.HasPrefix(string(text), "ok\n") {
		return 1
	}
	return 0
}

// watch calls die when the loop has published nothing for limit, and returns.
func watch(latest *atomic.Pointer[stats], every, limit time.Duration, die func(), stop <-chan struct{}) {
	tick := time.NewTicker(every)
	defer tick.Stop()
	for {
		select {
		case <-stop:
			return
		case <-tick.C:
		}
		if time.Since(latest.Load().at) > limit {
			die()
			return
		}
	}
}

// monitor starts what looks at the loop from outside it; call the result on the way out.
func (s *server) monitor(c config) (stop func()) {
	s.started = time.Now()
	st := s.stats(s.started)
	s.latest.Store(&st)
	done := make(chan struct{})
	go watch(&s.latest, 10*time.Second, deadAfter, func() { log.Fatal("the server loop stalled") }, done)
	if c.metrics != "" {
		go export(&s.latest, c.metrics, exportEvery, exportTimeout, done)
	}
	path, err := socketPath(c.listen)
	var l net.Listener
	if err == nil {
		l, err = serveStatus(path, &s.latest)
	}
	if err != nil {
		if op := (*net.OpError)(nil); errors.As(err, &op) {
			err = op.Err // without the address
		}
		log.Printf("status is not available: %v", err)
		return func() { close(done) }
	}
	return func() { close(done); l.Close() }
}
