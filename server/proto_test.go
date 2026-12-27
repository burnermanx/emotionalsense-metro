package main

import (
	"bytes"
	"testing"
)

func TestParse(t *testing.T) {
	key := bytes.Repeat([]byte{7}, keyLen)
	// a payload of n bytes that the type accepts, when n is in range
	body := func(kind byte, n int) []byte {
		b := make([]byte, n)
		code := func(from, to int) { // a reference by code
			if from >= 0 && to <= n && to-from >= 2 {
				b[from] = 1
				copy(b[from+1:to], bytes.Repeat([]byte{'A'}, n))
			}
		}
		switch {
		case kind == kindEnter && n != 9:
			code(0, n)
		case kind == kindMeet && n-addrLen-ticketLen != 9:
			code(addrLen+ticketLen, n)
		case kind == kindIntro && n-introMin+refMin != 9:
			code(4+addrLen+ticketLen, n-64)
		case kind == kindHost && n > 1+maxNotice:
			b[0] = optID
		}
		return b
	}
	for kind, size := range sizes {
		for _, n := range size {
			p := packet(kind, key, body(kind, n))
			if k, gk, b, ok := parse(p); !ok || k != kind || !bytes.Equal(gk, key) || len(b) != n {
				t.Errorf("type %#x, %d bytes: refused", kind, n)
			}
			if _, _, _, ok := parse(p[:len(p)-1]); ok {
				t.Errorf("type %#x: cut datagram accepted", kind)
			}
			if _, _, _, ok := parse(append(bytes.Clone(p), 0)); ok {
				t.Errorf("type %#x: longer datagram accepted", kind)
			}
		}
		if kind == kindMoved && len(size) == 2 {
			if _, _, _, ok := parse(packet(kind, key, make([]byte, addrLen+1))); ok {
				t.Error("MOVED of 7 accepted")
			}
		}
		for _, n := range []int{size[0] - 1, size[1] + 1} {
			if n < 0 {
				continue
			}
			if _, _, _, ok := parse(packet(kind, key, body(kind, n))); ok {
				t.Errorf("type %#x: payload of %d accepted", kind, n)
			}
		}
	}
	good := packet(kindPing, key, nil)
	for name, at := range map[string]int{"magic": 0, "version": 4, "type": 5, "length": 6} {
		p := bytes.Clone(good)
		p[at] ^= 0x40
		if _, _, _, ok := parse(p); ok {
			t.Errorf("wrong %s accepted", name)
		}
	}
	for name, p := range map[string][]byte{
		"empty":          nil,
		"option bit":     packet(kindHost, key, []byte{4, 'x'}),
		"id and no room": packet(kindHost, key, []byte{optID, 1, 2, 3, 4, 5, 6, 7, 8}),
		"long, no id":    packet(kindHost, key, make([]byte, maxNotice+2)),
		"check step":     packet(kindCheck, key, append([]byte{0, 0, 0, 0, 2}, make([]byte, checkLen-5)...)),
		"meet short id":  packet(kindMeet, key, make([]byte, meetMin+1)),
		"code letter":    packet(kindEnter, key, []byte{1, 'A', 'O'}),
		"code lowercase": packet(kindEnter, key, []byte{1, 'a'}),
		"enter form":     packet(kindEnter, key, []byte{2, 'A'}),
		"short id":       packet(kindEnter, key, make([]byte, 8)),
		"over 536":       packet(kindData, key, make([]byte, maxData+1)),
	} {
		if _, _, _, ok := parse(p); ok {
			t.Errorf("%s accepted", name)
		}
	}
}
