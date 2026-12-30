// The Network mode's server: matchmaking and UDP relay. See PROTOCOL.md.
package main

import (
	"context"
	"errors"
	"fmt"
	"log"
	"net"
	"net/netip"
	"os"
	"os/signal"
	"strconv"
	"strings"
	"sync/atomic"
	"syscall"
	"time"
)

// version is set at build time: -ldflags "-X main.version=..."
var version = "dev"

const (
	readBuffer = maxRoomsPkt + 1 // one more, so parse() refuses a cut datagram
	maxErrors  = 1000            // consecutive read errors
)

type config struct {
	listen            string
	maxRooms, maxKbps int
	metrics           string            // where OTLP metrics go; empty: nowhere
	fixed             bool              // METRO_LISTEN was given: the port is not drawn
	noRouter          bool              // METRO_ROUTER=off
	trust             map[[32]byte]bool // METRO_TRUST: servers taken by this one besides the list's
	block             []netip.Prefix    // METRO_BLOCK
}

func loadConfig(getenv func(string) string) (config, error) {
	c := config{listen: ":47310", maxRooms: 100, maxKbps: 16000}
	if v := getenv("METRO_LISTEN"); v != "" {
		c.listen, c.fixed = v, true
	}
	switch v := getenv("METRO_ROUTER"); v {
	case "":
	case "off":
		c.noRouter = true
	default:
		return c, fmt.Errorf("METRO_ROUTER=%q: want off, or nothing", v)
	}
	for _, o := range []struct {
		name     string
		to       *int
		min, max int
	}{
		{"METRO_MAX_ROOMS", &c.maxRooms, 1, 500},
		{"METRO_MAX_KBPS", &c.maxKbps, 1, 10_000_000},
	} {
		v := getenv(o.name)
		if v == "" {
			continue
		}
		n, err := strconv.Atoi(v)
		if err != nil || n < o.min || n > o.max {
			return c, fmt.Errorf("%s=%q: want a whole number from %d to %d", o.name, v, o.min, o.max)
		}
		*o.to = n
	}
	for _, v := range values(getenv("METRO_TRUST")) {
		k, ok := parseKey(v)
		if !ok {
			return c, fmt.Errorf("METRO_TRUST: %q is not a key of 64 hex digits", v)
		}
		if c.trust == nil {
			c.trust = map[[32]byte]bool{}
		}
		c.trust[k] = true
	}
	for _, v := range values(getenv("METRO_BLOCK")) {
		p, err := parseBlocked(v)
		if err != nil {
			return c, fmt.Errorf("METRO_BLOCK: %w", err)
		}
		c.block = append(c.block, p) // shortcut: read at start only; reload when an owner asks
	}
	if v := getenv("OTEL_EXPORTER_OTLP_ENDPOINT"); v != "" {
		var err error
		if c.metrics, err = metricsURL(v); err != nil {
			return c, err
		}
	}
	return c, nil
}

// values splits a comma-separated variable.
func values(v string) []string {
	return strings.FieldsFunc(v, func(r rune) bool { return r == ',' || r == ' ' })
}

func listen(address string) (*net.UDPConn, error) {
	a, err := net.ResolveUDPAddr("udp4", address)
	if err != nil {
		return nil, fmt.Errorf("METRO_LISTEN=%q: %w", address, err)
	}
	conn, err := net.ListenUDP("udp4", a)
	if err != nil {
		return nil, fmt.Errorf("METRO_LISTEN=%q: %w", address, err)
	}
	conn.SetReadBuffer(1 << 20) // best effort: the system may cap it
	return conn, nil
}

func socketServer(conn *net.UDPConn, maxRooms, maxKbps int) *server {
	s := newServer(maxRooms, maxKbps, func(p []byte, to netip.AddrPort) {
		conn.WriteToUDPAddrPort(p, to) // a lost datagram: the client repeats its request
	})
	ip := conn.LocalAddr().(*net.UDPAddr).IP
	s.knock = func(p []byte, to netip.AddrPort) {
		if other, err := net.ListenUDP("udp4", &net.UDPAddr{IP: ip}); err == nil {
			other.WriteToUDPAddrPort(p, to)
			other.Close()
		}
	}
	return s
}

// safeHandle keeps one bad packet from taking every match down. The line never carries the packet.
func (s *server) safeHandle(p []byte, from netip.AddrPort, now time.Time) {
	defer func() {
		if r := recover(); r != nil {
			s.drops.panics++
			log.Printf("recovered from a panic: %v", r)
		}
	}()
	s.handle(p, from, now)
}

// safeTick is the same for what runs by the clock.
func (s *server) safeTick(now time.Time) {
	defer func() {
		if r := recover(); r != nil {
			s.drops.panics++
			log.Printf("recovered from a panic: %v", r)
		}
	}()
	s.tick(now)
}

func (s *server) receive(conn *net.UDPConn, buf []byte) error {
	n, from, err := conn.ReadFromUDPAddrPort(buf)
	if err != nil {
		return err
	}
	s.packets[0]++
	s.octets[0] += uint64(n + udpOverhead)
	s.safeHandle(buf[:n], netip.AddrPortFrom(from.Addr().Unmap(), from.Port()), time.Now())
	return nil
}

// tooBig is Windows refusing a datagram longer than the buffer (WSAEMSGSIZE): a bad packet, not a
// broken socket. The number never shows up elsewhere.
func tooBig(err error) bool { return errors.Is(err, syscall.Errno(10040)) }

// serve runs until conn is closed.
func serve(conn *net.UDPConn, s *server) error {
	buf := make([]byte, readBuffer)
	var nextTick, nextLog time.Time
	var logged changes
	failed := 0
	for {
		if now := time.Now(); !now.Before(nextTick) { // by the clock, so a busy socket still ticks
			s.safeTick(now)
			st := s.stats(now)
			s.latest.Store(&st)
			if !now.Before(nextLog) {
				if c := st.changes(); c != logged {
					log.Print(st.line())
					logged = c
				}
				nextLog = now.Add(time.Minute)
			}
			nextTick = now.Add(time.Second)
			conn.SetReadDeadline(nextTick)
		}
		switch err := s.receive(conn, buf); {
		case err == nil:
			failed = 0
		case errors.Is(err, os.ErrDeadlineExceeded):
		case tooBig(err):
			s.drops.malformed++
		case errors.Is(err, net.ErrClosed):
			return nil
		default:
			if failed++; failed >= maxErrors {
				return fmt.Errorf("reading: %w", err)
			}
		}
	}
}

// findRouter returns the router to ask, or why there is none: "off", "direct" (this machine already
// has an internet address) or "none".
var findRouter = func(c config, listening netip.Addr) (*router, string) { // the tests give a fake one
	if c.noRouter {
		return nil, "off"
	}
	if listening.IsLoopback() {
		return nil, "none"
	}
	local := listening
	if local.IsUnspecified() {
		local = localTo(netip.MustParseAddrPort("198.51.100.1:9"))
	}
	if !local.IsValid() {
		return nil, "none"
	}
	if allowed(netip.AddrPortFrom(local, fallbackPort), false) {
		return nil, "direct"
	}
	gw, ok := defaultGateway(local)
	if !ok {
		return nil, "none"
	}
	if listening.IsUnspecified() {
		if local = localTo(netip.AddrPortFrom(gw, 5351)); !local.IsValid() {
			return nil, "none"
		}
	}
	return homeRouter(gw, local), ""
}

// localTo is the address this machine would send from. Connecting a UDP socket sends nothing.
func localTo(to netip.AddrPort) netip.Addr {
	c, err := net.DialUDP("udp4", nil, net.UDPAddrFromAddrPort(to))
	if err != nil {
		return netip.Addr{}
	}
	defer c.Close()
	return c.LocalAddr().(*net.UDPAddr).AddrPort().Addr().Unmap()
}

// openPort listens and asks the router for the same port. A drawn port that is taken, here or in
// the router, is drawn again.
func openPort(ctx context.Context, c *config, latest *atomic.Pointer[routerState]) (*net.UDPConn, *portMapper, error) {
	var path string
	var drawn bool
	if !c.fixed {
		var p uint16
		var err error
		path, err = portFile()
		p, drawn = choosePort(path, err)
		c.listen = ":" + strconv.Itoa(int(p))
	}
	for again := 0; ; again++ {
		conn, err := listen(c.listen)
		var pm *portMapper
		if err == nil {
			addr := conn.LocalAddr().(*net.UDPAddr).AddrPort()
			r, why := findRouter(*c, addr.Addr().Unmap())
			if r == nil {
				latest.Store(&routerState{state: why})
				return conn, nil, nil
			}
			pm = newPortMapper(r, addr.Port(), latest)
			err = pm.open(ctx)
		}
		taken := errors.Is(err, errConflict) || conn == nil
		if taken && drawn && again < redraws && ctx.Err() == nil {
			if conn != nil {
				conn.Close()
			}
			p := drawPort()
			if err := savePort(path, p); err != nil {
				return nil, nil, fmt.Errorf("keeping the port: %w", err)
			}
			c.listen = ":" + strconv.Itoa(int(p))
			continue
		}
		if conn == nil {
			return nil, nil, err
		}
		return conn, pm, nil // without the rule, if that is what the router said
	}
}

func run() error {
	c, err := loadConfig(os.Getenv)
	if err != nil {
		return err
	}
	path, pathErr := keyFile()
	priv, _, err := loadKey(path, pathErr)
	if err != nil {
		return err
	}
	ctx, cancel := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer cancel()
	var routed atomic.Pointer[routerState]
	conn, pm, err := openPort(ctx, &c, &routed)
	if err != nil {
		return err
	}
	defer conn.Close()
	if pm != nil {
		done := make(chan struct{})
		defer func() { cancel(); <-done; pm.close() }()
		go func() { defer close(done); pm.run(ctx) }()
	}
	if ctx.Err() != nil {
		return nil // shortcut: a rule the signal cut half way stays until it expires
	}
	context.AfterFunc(ctx, func() { conn.Close() })
	s := socketServer(conn, c.maxRooms, c.maxKbps)
	s.key, s.block = fmt.Sprintf("%x", priv.Public()), c.block
	s.router = &routed
	s.port = conn.LocalAddr().(*net.UDPAddr).AddrPort().Port()
	if pm != nil {
		s.poke = pm.poke
	}
	if err := s.joinMesh(os.Getenv("METRO_MESH"), priv); err != nil {
		return err
	}
	if s.mesh != nil {
		s.mesh.trust, s.mesh.block = c.trust, c.block
	}
	log.Printf("listening on UDP port %d, max rooms %d, max %d kbit/s, key %s, mesh version %d, approved %s",
		s.port, c.maxRooms, c.maxKbps, s.key, meshVersion, s.mesh.approval())
	defer s.monitor(c)()
	return serve(conn, s)
}

func main() {
	switch {
	case len(os.Args) == 1:
		if err := run(); err != nil {
			log.Fatal(err)
		}
	case len(os.Args) == 2 && os.Args[1] == "status":
		c, err := loadConfig(os.Getenv)
		var path string
		if err == nil && !c.fixed {
			c.listen = ":" + strconv.Itoa(int(keptPort()))
		}
		if err == nil {
			path, err = socketPath(c.listen)
		}
		if err != nil {
			log.Fatal(err)
		}
		os.Exit(status(path, os.Stdout, os.Stderr))
	case len(os.Args) == 2 && os.Args[1] == "key":
		path, pathErr := keyFile()
		priv, kept, err := loadKey(path, pathErr)
		if err != nil {
			log.Fatal(err)
		}
		if !kept {
			os.Exit(1) // loadKey said why
		}
		fmt.Printf("%x\n", priv.Public())
	case len(os.Args) == 4 && os.Args[1] == "check":
		path, pathErr := keyFile()
		priv, _, err := loadKey(path, pathErr)
		if err != nil {
			log.Fatal(err)
		}
		code, err := runCheck(os.Args[2], os.Args[3], priv, 5*time.Second, os.Stdout)
		if err != nil {
			fmt.Fprintln(os.Stderr, err)
		}
		os.Exit(code)
	default:
		fmt.Fprintln(os.Stderr, "usage: metro-server [status | key | check <host:port> <key>]")
		os.Exit(2)
	}
}
