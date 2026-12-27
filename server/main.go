// The Network mode's server: matchmaking and UDP relay. See PROTOCOL.md.
package main

import (
	"errors"
	"fmt"
	"log"
	"net"
	"net/netip"
	"os"
	"os/signal"
	"strconv"
	"syscall"
	"time"
)

const (
	readBuffer = maxPacket + 1 // one more, so parse() refuses a cut datagram
	maxErrors  = 1000          // consecutive read errors
)

type config struct {
	listen            string
	maxRooms, maxKbps int
}

func loadConfig(getenv func(string) string) (config, error) {
	c := config{listen: ":47310", maxRooms: 100, maxKbps: 16000}
	if v := getenv("METRO_LISTEN"); v != "" {
		c.listen = v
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
	return c, nil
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
	return newServer(maxRooms, maxKbps, func(p []byte, to netip.AddrPort) {
		conn.WriteToUDPAddrPort(p, to) // a lost datagram: the client repeats its request
	})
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

func (s *server) receive(conn *net.UDPConn, buf []byte) error {
	n, from, err := conn.ReadFromUDPAddrPort(buf)
	if err != nil {
		return err
	}
	s.safeHandle(buf[:n], netip.AddrPortFrom(from.Addr().Unmap(), from.Port()), time.Now())
	return nil
}

type stats struct {
	sessions, rooms, matches int
	drops                    drops
}

func (s *server) stats() stats {
	st := stats{sessions: len(s.sessions), rooms: len(s.rooms), drops: s.drops}
	for _, r := range s.rooms {
		if r.guest != nil {
			st.matches++
		}
	}
	return st
}

// tooBig is Windows refusing a datagram longer than the buffer (WSAEMSGSIZE): a bad packet, not a
// broken socket. The number never shows up elsewhere.
func tooBig(err error) bool { return errors.Is(err, syscall.Errno(10040)) }

// serve runs until conn is closed.
func serve(conn *net.UDPConn, s *server) error {
	buf := make([]byte, readBuffer)
	var nextTick, nextLog time.Time
	var logged stats
	failed := 0
	for {
		if now := time.Now(); !now.Before(nextTick) { // by the clock, so a busy socket still ticks
			s.tick(now)
			if !now.Before(nextLog) {
				if st := s.stats(); st != logged {
					d := st.drops
					log.Printf("sessions=%d rooms=%d matches=%d dropped: source=%d malformed=%d rate=%d auth=%d nopeer=%d panics=%d",
						st.sessions, st.rooms, st.matches, d.source, d.malformed, d.rate, d.auth, d.nopeer, d.panics)
					logged = st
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

func run() error {
	c, err := loadConfig(os.Getenv)
	if err != nil {
		return err
	}
	conn, err := listen(c.listen)
	if err != nil {
		return err
	}
	stop := make(chan os.Signal, 1)
	signal.Notify(stop, os.Interrupt, syscall.SIGTERM)
	go func() { <-stop; conn.Close() }()
	log.Printf("listening on UDP port %d, max rooms %d, max %d kbit/s", conn.LocalAddr().(*net.UDPAddr).Port, c.maxRooms, c.maxKbps)
	return serve(conn, socketServer(conn, c.maxRooms, c.maxKbps))
}

func main() {
	if err := run(); err != nil {
		log.Fatal(err)
	}
}
