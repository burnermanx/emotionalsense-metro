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
		if kind == kindEnter && n > 0 && n != 9 {
			b[0] = 1
			copy(b[1:], bytes.Repeat([]byte{'A'}, n))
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
		"option bit":     packet(kindHost, key, []byte{2, 'x'}),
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
