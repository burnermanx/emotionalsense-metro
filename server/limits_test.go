package main

import (
	"bytes"
	"testing"
	"time"
)

// One address repeating a valid OPEN gets its own share and no more; a LIST costs half a burst.
func TestPerAddressLimits(t *testing.T) {
	h := newHarness(t)
	a := addr(1, 4000)
	open := packet(kindOpen, nonceOf(7), append(bytes.Clone(h.cookieFor(a, nonceOf(7))), 1))
	answered := 0
	for range 100 {
		answered += len(h.do(a, open))
	}
	if answered != 20 {
		t.Errorf("OPENs answered at once: %d, want 20", answered)
	}
	other := h.open(addr(2, 4000), 1)
	h.now = h.now.Add(time.Second)
	for i := range 3 {
		if got := len(other.send(kindList, 0)); (got > 0) != (i < 2) {
			t.Errorf("LIST %d: %d replies", i+1, got)
		}
	}
}

func TestTickPanic(t *testing.T) {
	h := newHarness(t)
	h.s.sessions[addr(1, 1)] = nil
	h.s.safeTick(h.now)
	if h.s.drops.panics != 1 {
		t.Errorf("panics: %d", h.s.drops.panics)
	}
}
