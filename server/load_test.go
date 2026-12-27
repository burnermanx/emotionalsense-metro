package main

import (
	"encoding/binary"
	"flag"
	"net"
	"net/netip"
	"slices"
	"sync"
	"testing"
	"time"
)

var (
	target  = flag.String("target", "", "the server under load, for TestLoad")
	matches = flag.Int("matches", 100, "matches at once")
	seconds = flag.Int("seconds", 120, "of traffic")
	rate    = flag.Int("rate", 60, "packets a second from each player")
	size    = flag.Int("size", 100, "bytes of each DATA payload")
)

// tally is what one player received from the other.
type tally struct {
	seen                       []bool
	unique, repeated, disorder int
	refused                    int
	delays                     []time.Duration
}

// TestLoad plays -matches matches on a server over loopback, four players to an address: the
// server's limits are 4 rooms and 16 sessions per address.
func TestLoad(t *testing.T) {
	if *target == "" {
		t.Skip("no -target")
	}
	server := netip.MustParseAddrPort(*target)
	if *size < 12 || *size > maxData || *rate < 1 || *matches < 1 || *matches > 500 {
		t.Fatal("bad -size, -rate or -matches")
	}
	var peers []*peer
	for i := range *matches {
		ip := net.IPv4(127, 0, 1, byte(1+i/2)) // two owners and two guests each
		a, b := dialFrom(t, server, ip), dialFrom(t, server, ip)
		match(a, b)
		peers = append(peers, a, b)
	}

	start := time.Now()
	total := *seconds * *rate
	end := start.Add(time.Duration(*seconds) * time.Second)
	got := make([]tally, len(peers))
	sent := make([]int, len(peers))
	var wait sync.WaitGroup
	for i, c := range peers {
		c.conn.SetDeadline(end.Add(time.Second)) // one second for what is on the way
		got[i].seen = make([]bool, total)
		wait.Add(2)
		go func() {
			defer wait.Done()
			tick := time.NewTicker(time.Second / time.Duration(*rate))
			defer tick.Stop()
			p := packet(kindData, c.token, make([]byte, *size))
			ping := packet(kindPing, c.token, nil)
			for n := 0; n < total && time.Now().Before(end); n++ {
				<-tick.C
				binary.LittleEndian.PutUint32(p[headerLen:], uint32(n))
				binary.LittleEndian.PutUint64(p[headerLen+4:], uint64(time.Since(start)))
				c.write(p)
				sent[i]++
				if n%*rate == 0 {
					c.write(ping)
				}
			}
		}()
		go func() {
			defer wait.Done()
			r, highest := &got[i], -1
			buf := make([]byte, 2048)
			for {
				n, err := c.conn.Read(buf)
				if err != nil {
					return
				}
				kind, _, body, ok := parse(buf[:n])
				if !ok || kind == kindError {
					r.refused++
					continue
				}
				if kind != kindData {
					continue
				}
				seq := int(binary.LittleEndian.Uint32(body))
				if r.seen[seq] {
					r.repeated++
					continue
				}
				r.seen[seq] = true
				r.unique++
				if seq < highest {
					r.disorder++
				}
				highest = max(highest, seq)
				r.delays = append(r.delays, time.Since(start)-time.Duration(binary.LittleEndian.Uint64(body[4:])))
			}
		}()
	}
	wait.Wait()

	var all tally
	out := 0
	for i := range got {
		out += sent[i]
		all.unique += got[i].unique
		all.repeated += got[i].repeated
		all.disorder += got[i].disorder
		all.refused += got[i].refused
		all.delays = append(all.delays, got[i].delays...)
	}
	if len(all.delays) == 0 {
		t.Fatal("nothing arrived of", out)
	}
	slices.Sort(all.delays)
	at := func(percent int) time.Duration { return all.delays[(len(all.delays)-1)*percent/100] }
	t.Logf("matches=%d seconds=%d sent=%d received=%d lost=%d repeated=%d disorder=%d refused=%d delay p50=%v p99=%v max=%v",
		*matches, *seconds, out, all.unique, out-all.unique, all.repeated, all.disorder, all.refused, at(50), at(99), at(100))
	if out != all.unique || all.refused != 0 {
		t.Error("lost or refused packets")
	}
}
