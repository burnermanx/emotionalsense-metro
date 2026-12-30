// Counters and the snapshot the loop publishes. Nothing here names a player: counts only.
package main

import (
	"fmt"
	"runtime"
	"runtime/metrics"
	"strings"
	"time"
)

// reasons names the ERROR reasons; the index is the reason.
var reasons = [...]string{errInRoom: "in_room", errNoRoom: "no_room", errBusy: "busy", errFull: "full",
	errYourAddress: "your_address", errBadCodes: "bad_codes", errEdition: "edition"}

type count struct {
	name string
	n    uint64
}

func (d drops) counts() []count {
	return []count{{"source", d.source}, {"malformed", d.malformed}, {"rate", d.rate},
		{"auth", d.auth}, {"nopeer", d.nopeer}, {"panics", d.panics}, {"blocked", d.blocked}}
}

func refusedCounts(refused [len(reasons)]uint64) []count {
	c := make([]count, 0, len(reasons)-1)
	for i := 1; i < len(reasons); i++ {
		c = append(c, count{reasons[i], refused[i]})
	}
	return c
}

// stats is a copy of the server's state at one instant. packets and octets are in, then out; the
// bytes include the IP and UDP headers, as the output limit does.
type stats struct {
	sessions, rooms, matches int
	meshServers, meshRooms   int // active neighbours and the rooms they advertise
	maxRooms, maxKbps        int
	port, router             string
	cgnat, punch             string
	key, approved            string // this server's public key, and whether the list in use has it
	meshVersion              uint16
	output                   float64 // average, bit/s
	memory                   uint64
	goroutines               int
	packets, octets          [2]uint64
	drops                    drops
	refused                  [len(reasons)]uint64
	at, started              time.Time
}

func (s *server) stats(now time.Time) stats {
	st := stats{sessions: len(s.sessions), rooms: len(s.rooms), maxRooms: s.maxRooms, maxKbps: s.maxKbps,
		output: s.bps, goroutines: runtime.NumGoroutine(), packets: s.packets, octets: s.octets,
		drops: s.drops, refused: s.refused, at: now, started: s.started}
	st.port, st.router, st.cgnat, st.punch = portUnknown, s.routed().state, s.cgnat(), s.punch()
	if s.mesh != nil {
		st.port = s.mesh.reach.state()
	}
	st.key, st.meshVersion, st.approved = s.key, meshVersion, s.mesh.approval()
	for _, r := range s.rooms {
		if r.guest != nil {
			st.matches++
		}
	}
	if s.mesh != nil {
		for _, n := range s.mesh.active() {
			st.meshServers++
			st.meshRooms += len(n.rooms)
		}
	}
	// not ReadMemStats: that one stops the program
	m := []metrics.Sample{{Name: "/memory/classes/total:bytes"}, {Name: "/memory/classes/heap/released:bytes"}}
	metrics.Read(m)
	st.memory = m[0].Value.Uint64() - m[1].Value.Uint64()
	return st
}

// changes is what is worth a new log line: nothing in it moves on its own.
type changes struct {
	sessions, rooms, matches int
	meshServers, meshRooms   int
	port, router             string
	cgnat, punch             string
	drops                    drops
	refused                  [len(reasons)]uint64
}

func (st *stats) changes() changes {
	return changes{st.sessions, st.rooms, st.matches, st.meshServers, st.meshRooms,
		st.port, st.router, st.cgnat, st.punch, st.drops, st.refused}
}

func (st *stats) line() string {
	var b strings.Builder
	fmt.Fprintf(&b, "sessions=%d rooms=%d/%d matches=%d mesh=%d remote_rooms=%d output=%.0f/%d kbit/s port=%s router=%s cgnat=%s punch=%s dropped:",
		st.sessions, st.rooms, st.maxRooms, st.matches, st.meshServers, st.meshRooms, st.output/1000, st.maxKbps,
		st.port, st.router, st.cgnat, st.punch)
	for _, c := range st.drops.counts() {
		fmt.Fprintf(&b, " %s=%d", c.name, c.n)
	}
	b.WriteString(" refused:")
	for _, c := range refusedCounts(st.refused) {
		fmt.Fprintf(&b, " %s=%d", c.name, c.n)
	}
	return b.String()
}
