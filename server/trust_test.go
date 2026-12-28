// Who may join the mesh, what a server owner blocks and what one address may spend of a shared limit.
package main

import (
	"bytes"
	"crypto/ed25519"
	"crypto/sha256"
	"encoding/binary"
	"fmt"
	"log"
	"maps"
	"net/netip"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"
)

func pubAt(a netip.AddrPort) [32]byte { return [32]byte(keyAt(a).Public().(ed25519.PublicKey)) }

// meshOfThree runs three servers, the third one not on the list and in no other's METRO_TRUST.
func meshOfThree(t *testing.T) *network {
	w := newNetwork(t, nth(1), nth(2))
	w.unapproved = map[netip.AddrPort]bool{nth(3): true}
	for i := range 3 {
		w.start(nth(i + 1))
	}
	return w
}

func TestTrustUnapproved(t *testing.T) {
	w := meshOfThree(t)
	outsider := w.join(nth(3), 3, 1)
	room := outsider.host(0, "outside")
	w.run(3 * time.Minute)
	for _, a := range []netip.AddrPort{nth(1), nth(2)} {
		if n := w.servers[a].mesh.node(nth(3)); n != nil {
			t.Fatal(a, "registered it")
		}
		p := w.join(a, int(a.Addr().As4()[2]), 1)
		if total, _, _ := p.list(); total != 0 { // ROOMS
			t.Error(a, "lists its room")
		}
		if to := p.ask(kindEnter, append([]byte{1}, room.code...)...); w.got(p.addr, kindMoved) != nil {
			t.Error(a, "MOVED to it", to)
		}
		if b := p.reply(kindServerList, p.ask(kindServers)); bytes.Contains(b, appendAddr(nil, nth(3))) {
			t.Error(a, "SERVERLIST has it")
		}
	}
	for _, m := range w.log {
		if m.p[5] == kindPeers && m.to != nth(3) && bytes.Contains(m.p, appendAddr(nil, nth(3))) {
			t.Fatal("PEERS has it")
		}
	}
	// alone, it still serves its own players
	if total, _, _ := w.join(nth(3), 9, 1).list(); total != 1 {
		t.Error("the server outside the list does not work alone")
	}
}

func TestTrustOwner(t *testing.T) { // METRO_TRUST: that server only
	w := meshOfThree(t)
	w.servers[nth(1)].mesh.trust = map[[32]byte]bool{pubAt(nth(3)): true}
	w.run(3 * time.Minute)
	if n := w.servers[nth(1)].mesh.node(nth(3)); n == nil || !n.active {
		t.Fatal("trusted and not a neighbour")
	}
	if w.servers[nth(2)].mesh.node(nth(3)) != nil {
		t.Fatal("trusted by the one that did not say so")
	}
}

func TestTrustTakenOut(t *testing.T) {
	w, _ := triangle(t)
	w.run(10 * time.Second)
	l := w.list
	l.keys = maps.Clone(l.keys)
	delete(l.keys, pubAt(nth(3)))
	w.servers[nth(1)].mesh.updates <- l
	w.run(time.Second)
	if w.servers[nth(1)].mesh.node(nth(3)) != nil || w.activeAt(nth(1)) != 1 {
		t.Fatal("still a neighbour")
	}
	w.run(10 * time.Minute)
	if w.servers[nth(1)].mesh.node(nth(3)) != nil {
		t.Fatal("came back")
	}
}

func TestTrustRestart(t *testing.T) {
	w, p := triangle(t)
	hostAll(p)
	w.run(20 * time.Minute) // the counters are high
	m := w.servers[nth(1)].mesh
	high := m.node(nth(2)).got
	old := w.servers[nth(2)].mesh.prefix
	w.stop(nth(2))
	w.run(2 * time.Second)
	w.start(nth(2))
	if w.servers[nth(2)].mesh.prefix != old {
		t.Fatal("another code prefix")
	}
	w.join(nth(2), 7, 1).host(0, "again")
	w.run(10 * time.Second) // less than meshSilence: the record is the old one
	n := m.node(nth(2))
	if n == nil || !n.active || n.got[n.latest] >= max(high[0], high[1]) ||
		!strings.Contains(fmt.Sprint(n.rooms), fmt.Sprint([]byte("again"))) {
		t.Fatalf("not heard after the restart: %+v, counters before %v", n, high)
	}
}

// A new nonce starts a count; the packets under the other one stay used.
func TestTrustReplay(t *testing.T) {
	w := newNetwork(t)
	s := w.start(nth(1))
	e, ok := w.dialEvil(node4(40, 0, 0, 1), nth(1), 9)
	if !ok {
		t.Fatal("no handshake")
	}
	e.announce()
	old := e.signed(kindAnnounce, announceList(false, nil))
	e.send(old)
	n := s.mesh.node(e.addr)
	heard := n.seen
	w.run(time.Second)
	e.send(old)
	if n.seen != heard {
		t.Fatal("the same packet twice")
	}
}

func TestTrustOneNodeAKey(t *testing.T) {
	w := newNetwork(t)
	s := w.start(nth(1))
	e, _ := w.dialEvil(node4(40, 0, 0, 1), nth(1), 9)
	e.announce()
	moved, ok := w.dialEvil(node4(40, 0, 0, 2), nth(1), 9)
	if !ok || s.mesh.node(e.addr) == nil {
		t.Fatal("the old record went before the new one proved itself")
	}
	moved.announce()
	if s.mesh.node(e.addr) != nil || len(s.mesh.active()) != 1 {
		t.Fatal("two nodes for one key")
	}
}

func TestTrustPrefix(t *testing.T) {
	a, b := samePrefix()
	ka, _ := parseKey(a)
	kb, _ := parseKey(b)
	w := newNetwork(t)
	s := w.start(nth(1))
	if s.meshRegister(node4(40, 0, 0, 1), ka[:], [keyLen]byte{1}, 1, w.now) == nil {
		t.Fatal("not registered")
	}
	if s.meshRegister(node4(40, 0, 0, 2), kb[:], [keyLen]byte{2}, 1, w.now) != nil {
		t.Fatal("a second server with the same codes")
	}
}

func TestTrustVersion(t *testing.T) {
	var out bytes.Buffer
	log.SetOutput(&out)
	defer log.SetOutput(os.Stderr)
	for _, c := range []struct {
		one, two uint16
		in       bool
	}{{3, 5, true}, {5, 3, true}, {2, 5, false}, {5, 2, false}} {
		for _, first := range []int{1, 2} { // who dials
			out.Reset()
			w := newNetwork(t, nth(3-first))
			w.versions = map[netip.AddrPort]uint16{nth(1): c.one, nth(2): c.two}
			w.start(nth(3 - first))
			w.start(nth(first))
			w.approve(keyAt(nth(first)))
			w.run(time.Minute)
			got := w.activeAt(nth(1)) == 1 && w.activeAt(nth(2)) == 1
			none := len(w.servers[nth(1)].mesh.nodes) == 0 && len(w.servers[nth(2)].mesh.nodes) == 0
			if got != c.in || !c.in && !none {
				t.Errorf("versions %d and %d, %d dials: in %v", c.one, c.two, first, got)
			}
			old := fmt.Sprintf("this server is too old for a neighbour (version %d,", min(c.one, c.two))
			if n := strings.Count(out.String(), "too old"); !c.in && (n != 1 || !strings.Contains(out.String(), old)) || c.in && n != 0 {
				t.Errorf("versions %d and %d, %d dials: log %q", c.one, c.two, first, out.String())
			}
		}
	}
}

func TestTrustBlock(t *testing.T) {
	for _, meshed := range []bool{true, false} {
		w := newNetwork(t, nth(1))
		s := w.start(nth(1))
		if !meshed {
			s.mesh = nil
		} else {
			s.mesh.block = prefixes("20.0.2.0/24", "30.0.7.1/32")
		}
		s.block = prefixes("20.0.2.0/24", "30.0.7.1/32")
		w.start(nth(2))
		bad := node4(30, 0, 7, 1)
		w.clients[bad] = nil
		w.post(packet(kindHello, nonceOf(1), make([]byte, 16)), bad, nth(1), w.now)
		from := len(w.log)
		w.run(time.Minute)
		for _, m := range w.log[from:] {
			if m.from == nth(1) && (m.to == bad || m.to == nth(2)) {
				t.Fatalf("mesh %v: sent %#x to a blocked address", meshed, m.p[5])
			}
		}
		if len(w.clients[bad]) != 0 || s.drops.blocked == 0 {
			t.Fatal(meshed, "answered", s.drops.blocked)
		}
		w.join(nth(1), 8, 1) // another address still gets in
	}
}

// 2500 forged OPEN a second: the shared limit is not theirs to spend.
func TestTrustForgedOpens(t *testing.T) {
	h := newHarness(t)
	real := addr(1, 1)
	cookie := bytes.Clone(h.cookieFor(real, nonceOf(1)))
	for i := range 2500 {
		h.do(addr(100+i, 1), packet(kindOpen, nonceOf(2), append(make([]byte, keyLen), 1)))
	}
	out := h.do(real, packet(kindOpen, nonceOf(1), append(cookie, 1)))
	if len(out) != 1 || out[0].p[5] != kindWelcome {
		t.Fatal("kept out", out)
	}
}

// 120 addresses guessing as fast as each may, and a right code still gets in.
func TestTrustGuessers(t *testing.T) {
	h := newHarness(t)
	owner := h.open(addr(1, 1), 1)
	code := owner.stateOf(owner.host(optPrivate, "n")).code
	wrong := strings.Repeat("2", codeLen)
	var guessers []*client
	for i := range 120 {
		guessers = append(guessers, h.open(addr(100+i, 1), 1))
	}
	legit := h.open(addr(2, 1), 1)
	h.now = h.now.Add(time.Second)
	for _, g := range guessers {
		g.enterCode(wrong)
	}
	if legit.stateOf(legit.enterCode(code)).role != roleGuest {
		t.Fatal("kept out")
	}
}

// One player repeating MEET, and 120 guessing codes through INTRO, leave the others served.
func TestTrustMeet(t *testing.T) {
	w := newNetwork(t, nth(1), nth(2))
	w.start(nth(1))
	h := w.start(nth(2))
	w.run(5 * time.Second)
	owner := w.join(nth(2), 4, 1)
	room := owner.host(optPrivate, "match")
	loud, quiet := w.join(nth(1), 5, 1), w.join(nth(1), 6, 1)
	right := meetBody(nth(2), make([]byte, ticketLen), append([]byte{1}, room.code...))
	wrong := meetBody(nth(2), make([]byte, ticketLen), append([]byte{1}, h.mesh.prefix+strings.Repeat("2", codeLen)...))
	for range 50 {
		w.post(packet(kindMeet, loud.token, wrong), loud.addr, nth(1), w.now)
	}
	w.clients[quiet.addr] = nil
	quiet.ask(kindMeet, right...)
	if w.got(quiet.addr, kindKnock) == nil {
		t.Fatal("one player's MEET used up everybody's")
	}
	s := w.servers[nth(1)]
	for i := range 120 { // the neighbour passes each one on
		c := &session{addr: node4(31, 0, byte(i), 1)}
		w.now = w.now.Add(250 * time.Millisecond)
		w.alive()
		s.meet(c, wrong, w.now)
		w.deliver()
	}
	w.run(2 * time.Second)
	w.clients[quiet.addr] = nil
	quiet.ask(kindMeet, right...)
	if w.got(quiet.addr, kindKnock) == nil {
		t.Fatal("wrong codes from others silenced the neighbour")
	}
}

func TestTrustKey(t *testing.T) {
	dir := t.TempDir()
	path := filepath.Join(dir, "metro-server", "key")
	priv, kept, err := loadKey(path, nil)
	if err != nil || !kept {
		t.Fatal(kept, err)
	}
	if st, _ := os.Stat(path); st.Mode().Perm() != 0o600 || st.Size() != 65 {
		t.Fatal(st.Mode(), st.Size())
	}
	if again, _, err := loadKey(path, nil); err != nil || !again.Equal(priv) {
		t.Fatal("another key", err)
	}
	for _, damage := range []string{"", "xyz\n", strings.Repeat("a", 62), strings.Repeat("a", 66)} {
		os.WriteFile(path, []byte(damage), 0o600)
		if _, _, err := loadKey(path, nil); err == nil || !strings.Contains(err.Error(), "delete it") {
			t.Errorf("%q: %v", damage, err)
		}
		if b, _ := os.ReadFile(path); string(b) != damage {
			t.Error("written over", damage)
		}
	}
	good := []byte(strings.Repeat("a", 64))
	os.WriteFile(path, good, 0o600)
	os.Chmod(path, 0)
	if os.Geteuid() != 0 {
		if _, _, err := loadKey(path, nil); err == nil {
			t.Error("an unreadable key was replaced")
		}
	}
	os.Chmod(path, 0o600)
	if b, _ := os.ReadFile(path); !bytes.Equal(b, good) {
		t.Error("written over")
	}
	// nowhere to write: a key in memory only
	ro := filepath.Join(dir, "ro")
	os.Mkdir(ro, 0o500)
	defer os.Chmod(ro, 0o700)
	if os.Geteuid() != 0 {
		if priv, kept, err := loadKey(filepath.Join(ro, "metro-server", "key"), nil); err != nil || kept || priv == nil {
			t.Error(kept, err)
		}
	}
}

func TestTrustConfig(t *testing.T) {
	sum := sha256.Sum256(binary.LittleEndian.AppendUint16(nil, 1))
	key := fmt.Sprintf("%x", sum)
	env := map[string]string{"METRO_TRUST": key + ", " + keyA, "METRO_BLOCK": "1.2.3.4,10.0.0.0/8"}
	c, err := loadConfig(func(k string) string { return env[k] })
	if err != nil || len(c.trust) != 2 || !c.trust[sum] || len(c.block) != 2 {
		t.Fatal(c, err)
	}
	for k, v := range map[string]string{"METRO_TRUST": "abc", "METRO_BLOCK": "example.org"} {
		env = map[string]string{k: v}
		if _, err := loadConfig(func(k string) string { return env[k] }); err == nil {
			t.Errorf("%s=%s accepted", k, v)
		}
	}
	m := newMesh(keyAt(nth(1)))
	if m.approval() != "unknown" {
		t.Error(m.approval())
	}
	m.list.read = true
	if m.approval() != "no" {
		t.Error(m.approval())
	}
	m.list.keys = map[[32]byte]bool{pubAt(nth(1)): true}
	if m.approval() != "yes" {
		t.Error(m.approval())
	}
}
