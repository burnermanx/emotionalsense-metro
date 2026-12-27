package main

import (
	mrand "math/rand/v2"
	"net/netip"
	"sync/atomic"
	"testing"
	"time"
)

// nat is a home router: what it wrote to can answer it, the rest is dropped.
type nat struct {
	forward bool                                 // the port is open
	ipOnly  bool                                 // it remembers only the address it wrote to, not the port
	strict  bool                                 // another source port for each destination
	table   map[[2]netip.AddrPort]netip.AddrPort // {peer, outside} -> inside
	next    uint16
}

// lan is an address of the home network: it reaches the server without going through the router.
func lan(id byte) netip.AddrPort { return node4(192, 168, 7, id) }

func (n *nat) out(from, to netip.AddrPort) netip.AddrPort {
	if to.Addr().IsPrivate() {
		return from
	}
	if n.table == nil {
		n.table = map[[2]netip.AddrPort]netip.AddrPort{}
	}
	outside := from
	if n.strict {
		found := false
		for k, inside := range n.table {
			if k[0] == to && inside == from {
				outside, found = k[1], true
			}
		}
		if !found {
			n.next++
			outside = netip.AddrPortFrom(from.Addr(), 61000+n.next)
		}
	}
	n.table[[2]netip.AddrPort{to, outside}] = from
	return outside
}

func (n *nat) in(from, to netip.AddrPort) (netip.AddrPort, bool) {
	if from.Addr().IsPrivate() {
		return to, true
	}
	if inside, ok := n.table[[2]netip.AddrPort{from, to}]; ok {
		return inside, true
	}
	if n.ipOnly {
		for k, inside := range n.table {
			if k[0].Addr() == from.Addr() && k[1] == to {
				return inside, true
			}
		}
	}
	return to, n.forward
}

// home is a mesh of entries with one more server, at nth(9), behind a router.
func home(t *testing.T, entries int, router *nat) (w *network, h *server) {
	var list []netip.AddrPort
	for i := 1; i <= entries; i++ {
		list = append(list, nth(i))
	}
	w = newNetwork(t, list...)
	for _, a := range list {
		w.start(a)
	}
	w.run(10 * time.Second)
	if router != nil {
		w.nats = map[netip.Addr]*nat{nth(9).Addr(): router}
	}
	return w, w.start(nth(9))
}

func TestReach(t *testing.T) {
	for _, c := range []struct {
		name    string
		entries int
		router  *nat
		port    string
		punch   string
	}{
		{"no router", 3, nil, portOpen, "yes"},
		{"forwarded", 3, &nat{forward: true}, portOpen, "yes"},
		{"closed", 3, &nat{}, portClosed, "yes"},
		{"address only", 3, &nat{ipOnly: true}, portClosed, "yes"},
		{"strict", 3, &nat{strict: true}, portClosed, "no"},
		{"two entries", 2, &nat{}, portClosed, "yes"},
		{"one entry", 1, &nat{}, portUnknown, "unknown"},
		{"no entry but itself", 0, nil, portUnknown, "unknown"},
	} {
		t.Run(c.name, func(t *testing.T) {
			w, h := home(t, c.entries, c.router)
			w.run(20 * time.Second)
			if st := h.stats(w.now); st.port != c.port || st.punch != c.punch {
				t.Errorf("port %s, punch %s; want %s, %s", st.port, st.punch, c.port, c.punch)
			}
			if c.entries == 0 {
				return
			}
			if n := w.activeAt(nth(9)); n != c.entries {
				t.Error("neighbours:", n)
			}
			// a closed server: its rooms are listed, its address is not
			w.joinAt(lan(2), nth(9), 1, 1).host(0, "home")
			w.run(5 * time.Second)
			q := w.join(nth(1), 2, 1)
			if _, rooms, _ := q.list(); rooms["home"].Addr() != nth(9).Addr() {
				t.Error("ROOMS:", rooms)
			}
			addrs, _ := readServers(q.reply(kindServerList, q.ask(kindServers)))
			want := c.entries - 1
			if c.port != portClosed {
				want++
			}
			if len(addrs) != want {
				t.Error("SERVERLIST:", addrs)
			}
		})
	}
}

// TestReachAgain: after losing everyone it checks again, and what was written before lets nothing in.
func TestReachAgain(t *testing.T) {
	router := &nat{}
	w, h := home(t, 3, router)
	w.run(20 * time.Second)
	cut := func(from, to netip.AddrPort) bool { return from.Addr() == nth(9).Addr() || to.Addr() == nth(9).Addr() }
	h.poke = make(chan struct{}, 1)
	w.cut = cut
	w.run(meshSilence + 5*time.Second)
	if st := h.stats(w.now); st.port != portUnknown || len(h.poke) != 1 {
		t.Fatal("still", st.port, len(h.poke))
	}
	w.cut = nil
	w.run(6 * time.Minute) // the dials had backed off
	if st := h.stats(w.now); st.port != portClosed || st.meshServers != 3 {
		t.Error(st.port, st.meshServers)
	}
	router.forward = true
	w.cut = cut
	w.run(meshSilence + 5*time.Second)
	w.cut = nil
	w.run(6 * time.Minute)
	if st := h.stats(w.now); st.port != portOpen {
		t.Error("after opening:", st.port)
	}
}

// TestReachLoss: losing one packet in five does not make an open server look closed.
func TestReachLoss(t *testing.T) {
	open := 0
	for seed := range uint64(20) {
		w, h := home(t, 5, &nat{forward: true})
		w.rng, w.loss = mrand.New(mrand.NewPCG(seed, 7)), 0.2
		w.run(40 * time.Second)
		switch h.stats(w.now).port {
		case portClosed:
			t.Error("seed", seed, "closed")
		case portOpen:
			open++
		}
	}
	t.Log(open, "of 20 open, the rest undecided")
}

func TestReachWhy(t *testing.T) {
	w, h := home(t, 3, &nat{})
	w.run(20 * time.Second)
	rs := h.router
	if rs != nil {
		t.Fatal("a router nobody asked")
	}
	for _, c := range []struct{ state, external, cgnat string }{
		{"none", "", "unknown"},
		{"mapped", nth(9).Addr().String(), "no"},
		{"refused", "0.0.0.0", "yes"},
		{"mapped", "100.64.0.2", "yes"},
		{"mapped", "192.168.1.2", "yes"},
		{"mapped", "20.9.9.9", "yes"}, // the neighbours see another one
		{"direct", "", "no"},
	} {
		now := routerState{state: c.state}
		if c.external != "" {
			now.external = netip.MustParseAddr(c.external)
		}
		h.router = new(atomic.Pointer[routerState])
		h.router.Store(&now)
		if st := h.stats(w.now); st.router != c.state || st.cgnat != c.cgnat {
			t.Error(c, "->", st.router, st.cgnat)
		}
		n := h.mesh.active()[0] // one of the three lies
		was := n.seenAs
		n.seenAs = netip.MustParseAddrPort("20.66.66.66:6666")
		if st := h.stats(w.now); st.cgnat != c.cgnat || st.punch != "yes" {
			t.Error(c, "with a liar ->", st.cgnat, st.punch)
		}
		n.seenAs = was
	}
}
