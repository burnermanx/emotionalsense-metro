package main

import (
	"encoding/hex"
	"os"
	"strings"
	"testing"
)

// examples builds one packet of each type with made-up values. PROTOCOL.md carries the same bytes.
func examples() (names []string, packets map[string][]byte) {
	seq := func(first byte, n int) []byte {
		b := make([]byte, n)
		for i := range b {
			b[i] = first + byte(i)
		}
		return b
	}
	nonce, token, cookie := seq(0x00, 16), seq(0xa0, 16), seq(0xc0, 16)
	id := [8]byte(seq(0x50, 8))
	notice := []byte("room")
	packets = map[string][]byte{}
	add := func(name string, kind byte, key []byte, body ...[]byte) {
		var b []byte
		for _, x := range body {
			b = append(b, x...)
		}
		names = append(names, name)
		packets[name] = packet(kind, key, b)
	}
	add("HELLO", kindHello, nonce, make([]byte, 16))
	add("OPEN", kindOpen, nonce, cookie, []byte{1})
	add("PING", kindPing, token)
	add("LIST", kindList, token, []byte{0})
	add("HOST", kindHost, token, []byte{0}, notice)
	add("ENTER_ID", kindEnter, token, []byte{0}, id[:])
	add("ENTER_CODE", kindEnter, token, []byte{1}, []byte("ABC234"))
	add("KICK", kindKick, token, []byte{1, 0})
	add("LEAVE", kindLeave, token, id[:])
	add("DATA", kindData, token, []byte("hello"))
	add("CHALLENGE", kindChallenge, nonce, cookie)
	add("WELCOME", kindWelcome, nonce, token)
	add("VERSION", kindVersion, nil, []byte{1, 1})
	add("ROOMS", kindRooms, token, roomsBody(0, 1, []listing{{id, notice}}))
	add("STATE_OWNER", kindState, token, stateInfo{number: 2, role: roleOwner, slot: 1, id: id, code: "ABC234"}.body())
	add("STATE_GUEST", kindState, token, stateInfo{number: 2, role: roleGuest, slot: 1, id: id, notice: notice}.body())
	add("ERROR", kindError, token, []byte{kindEnter, errNoRoom})
	return
}

func TestProtocolDoc(t *testing.T) {
	doc, err := os.ReadFile("PROTOCOL.md")
	if err != nil {
		t.Fatal(err)
	}
	_, block, found := strings.Cut(string(doc), "```examples\n")
	block, _, closed := strings.Cut(block, "```")
	if !found || !closed {
		t.Fatal("PROTOCOL.md has no examples block")
	}
	names, want := examples()
	lines := strings.Split(strings.TrimSpace(block), "\n")
	if len(lines) != len(names) {
		t.Errorf("%d examples in PROTOCOL.md, %d in the code", len(lines), len(names))
	}
	seen := map[byte]bool{}
	for _, line := range lines {
		name, h, _ := strings.Cut(line, " ")
		got, err := hex.DecodeString(h)
		if err != nil || string(got) != string(want[name]) {
			t.Errorf("%s: PROTOCOL.md differs from the code:\n%s\n%x", name, h, want[name])
			continue
		}
		kind, _, _, ok := parse(got)
		if !ok {
			t.Errorf("%s is refused by the reader", name)
		}
		seen[kind] = true
	}
	if len(seen) != len(sizes) {
		t.Errorf("%d types in the examples, %d exist", len(seen), len(sizes))
	}
}
