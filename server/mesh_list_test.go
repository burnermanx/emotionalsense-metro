package main

import (
	"bytes"
	"context"
	"crypto/sha256"
	"encoding/binary"
	"encoding/hex"
	"fmt"
	"net/http"
	"net/http/httptest"
	"net/netip"
	"os"
	"path/filepath"
	"strings"
	"sync/atomic"
	"testing"
	"time"
)

const (
	keyA = "1111111111111111111111111111111111111111111111111111111111111111"
	keyB = "2222222222222222222222222222222222222222222222222222222222222222"
	keyC = "3333333333333333333333333333333333333333333333333333333333333333"

	goodList = `{"format": 1, "new": true, "servers": [{"host": "one.example.org", "port": 47310, "key": "` + keyA + `"}], "blocked": ["93.184.216.7", "45.33.0.0/16"]}`
)

// listOf is a list with one server: the fields given and a good key.
func listOf(fields string) string {
	return `{"format":1,"servers":[{` + fields + `,"key":"` + keyA + `"}]}`
}

func keyed(key string) string { return `{"host":"a","port":2000,"key":"` + key + `"}` }

// samePrefix are two keys that give their servers the same codes.
func samePrefix() (a, b string) {
	seen := map[string]string{}
	for i := 0; ; i++ {
		k := sha256.Sum256(binary.LittleEndian.AppendUint64(nil, uint64(i)))
		if other, ok := seen[codePrefix(k[:])]; ok {
			return other, hex.EncodeToString(k[:])
		}
		seen[codePrefix(k[:])] = hex.EncodeToString(k[:])
	}
}

func servers(n int, one string) string {
	return "[" + strings.TrimSuffix(strings.Repeat(one+",", n), ",") + "]"
}

var badLists = map[string]string{
	"empty":        "",
	"not JSON":     "{",
	"trailing":     `{"format":1} x`,
	"format":       `{"format":2}`,
	"no format":    `{}`,
	"33 servers":   `{"format":1,"servers":` + servers(33, `{"host":"a","port":2000}`) + `}`,
	"1025 blocked": `{"format":1,"blocked":` + servers(1025, `"1.2.3.4"`) + `}`,
	"host case":    listOf(`"host":"A.org","port":2000`),
	"host empty":   listOf(`"port":2000`),
	"host long":    listOf(`"host":"` + strings.Repeat("a", 254) + `","port":2000`),
	"host slash":   listOf(`"host":"a/b","port":2000`),
	"low port":     listOf(`"host":"a","port":53`),
	"high port":    listOf(`"host":"a","port":65536`),
	"no key":       `{"format":1,"servers":[{"host":"a","port":2000}]}`,
	"short key":    `{"format":1,"servers":[` + keyed(keyA[2:]) + `]}`,
	"long key":     `{"format":1,"servers":[` + keyed(keyA+"11") + `]}`,
	"key not hex":  `{"format":1,"servers":[` + keyed("g"+keyA[1:]) + `]}`,
	"key twice":    `{"format":1,"servers":[` + keyed(keyA) + "," + keyed(keyA) + `]}`,
	"blocked name": `{"format":1,"blocked":["example.org"]}`,
	"blocked v6":   `{"format":1,"blocked":["::1"]}`,
	"over 64 KiB":  `{"format":1,"x":"` + strings.Repeat("a", maxList) + `"}`,
}

func TestParseServers(t *testing.T) {
	l, err := parseServers([]byte(goodList))
	if err != nil || len(l.servers) != 1 || len(l.blocked) != 2 || l.private {
		t.Fatal(l, err)
	}
	n := netList{blocked: l.blocked}
	if !n.blocks(netip.MustParseAddr("93.184.216.7")) || !n.blocks(netip.MustParseAddr("45.33.9.9")) || n.blocks(netip.MustParseAddr("93.184.216.8")) {
		t.Error("blocking")
	}
	a, b := samePrefix()
	if _, err := parseServers([]byte(`{"format":1,"servers":[` + keyed(a) + "," + keyed(b) + `]}`)); err == nil {
		t.Error("two keys with one code prefix accepted")
	}
	if k := l.keys(); len(k) != 1 || !k[[32]byte(bytes.Repeat([]byte{0x11}, 32))] {
		t.Error("keys", k)
	}
	for name, bad := range badLists {
		if _, err := parseServers([]byte(bad)); err == nil {
			t.Errorf("%s accepted", name)
		}
	}
}

// The repository's file: what CI runs to check a change to it.
func TestServersFile(t *testing.T) {
	data, err := os.ReadFile("servers.json")
	if err != nil {
		t.Fatal(err)
	}
	l, err := parseServers(data)
	if err != nil || l.private {
		t.Fatal(l, err)
	}
}

func TestAllowed(t *testing.T) {
	ap := func(ip string) netip.AddrPort { return netip.AddrPortFrom(netip.MustParseAddr(ip), 47310) }
	for _, ip := range []string{"1.1.1.1", "93.184.216.34", "100.128.0.1", "172.32.0.1", "223.255.255.254"} {
		if !allowed(ap(ip), false) {
			t.Errorf("%s refused", ip)
		}
	}
	for _, ip := range []string{"10.0.0.1", "172.16.0.1", "172.31.255.255", "192.168.1.1", "127.0.0.1"} {
		if allowed(ap(ip), false) || !allowed(ap(ip), true) {
			t.Errorf("%s: only a private list may use it", ip)
		}
	}
	for _, ip := range []string{"0.0.0.0", "0.1.2.3", "224.0.0.1", "239.1.1.1", "169.254.1.1", "100.64.0.1", "100.127.0.1",
		"192.0.0.8", "192.0.2.1", "198.18.0.1", "198.19.0.1", "198.51.100.1", "203.0.113.1", "240.0.0.1", "255.255.255.255", "::1", "2001:db8::1"} {
		if allowed(ap(ip), false) || allowed(ap(ip), true) {
			t.Errorf("%s allowed", ip)
		}
	}
	for _, port := range []uint16{0, 53, 1023} {
		if allowed(netip.AddrPortFrom(netip.MustParseAddr("1.1.1.1"), port), true) {
			t.Errorf("port %d allowed", port)
		}
	}
}

func fakeDNS(_ context.Context, host string) ([]netip.Addr, error) {
	ip, ok := map[string]string{"one.example.org": "93.184.216.34", "two.example.org": "1.1.1.1", "home.example.org": "192.168.0.2"}[host]
	if !ok {
		return nil, fmt.Errorf("no such host")
	}
	return []netip.Addr{netip.MustParseAddr(ip)}, nil
}

func TestFetch(t *testing.T) {
	var current atomic.Value // the handler of the silent case is still running when the next one is set
	reply := func(h http.HandlerFunc) { current.Store(h) }
	web := httptest.NewTLSServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) { current.Load().(http.HandlerFunc)(w, r) }))
	defer web.Close()
	f, err := newFetcher(web.URL + "/servers.json")
	if err != nil {
		t.Fatal(err)
	}
	trusting := web.Client().Transport
	f.client.Transport, f.client.Timeout, f.lookup = trusting, 200*time.Millisecond, fakeDNS
	body := func(s string) http.HandlerFunc {
		return func(w http.ResponseWriter, _ *http.Request) { w.Write([]byte(s)) }
	}
	// the embedded copy until a first good download
	reply(http.NotFound)
	if l, wait, err := f.step(); err == nil || wait != time.Minute || len(l.entries) != 0 {
		t.Fatal(l, wait, err)
	}
	reply(body(goodList))
	want := netip.MustParseAddrPort("93.184.216.34:47310")
	l, wait, err := f.step()
	if err != nil || wait != listRefresh || len(l.entries) != 1 || l.entries[0] != want || len(l.blocked) != 2 {
		t.Fatal(l, wait, err)
	}
	other := listOf(`"host":"two.example.org","port":47310`)
	block := make(chan struct{})
	defer close(block)
	bad := map[string]http.HandlerFunc{
		"404":      http.NotFound,
		"redirect": func(w http.ResponseWriter, r *http.Request) { http.Redirect(w, r, "/other", http.StatusFound) },
		"201":      func(w http.ResponseWriter, _ *http.Request) { w.WriteHeader(201); w.Write([]byte(other)) },
		"huge":     body(`{"format":1,"x":"` + strings.Repeat("a", 4<<20) + `"}`),
		"bad file": body(`{"format":9}`),
		"silent":   func(http.ResponseWriter, *http.Request) { <-block },
		"cert":     body(other),
	}
	waits := []time.Duration{}
	for name, h := range bad {
		f.client.Transport = trusting
		reply(h)
		if name == "cert" {
			f.client.Transport = nil // the system's roots do not know the test certificate
		}
		if name == "redirect" {
			reply(func(w http.ResponseWriter, r *http.Request) {
				if r.URL.Path == "/other" {
					w.Write([]byte(other))
					return
				}
				h(w, r)
			})
		}
		l, wait, err := f.step()
		waits = append(waits, wait)
		if err == nil || len(l.entries) != 1 || l.entries[0] != want || len(l.blocked) != 2 {
			t.Errorf("%s: %v %v", name, l, err)
		}
	}
	if got := fmt.Sprint(waits); got != "[1m0s 2m0s 4m0s 8m0s 16m0s 30m0s 30m0s]" {
		t.Error("waits", got)
	}
	// private is not honoured from the network
	f.client.Transport = trusting
	reply(body(`{"private":true,` + listOf(`"host":"home.example.org","port":47310`)[1:]))
	if l, _, err := f.step(); err != nil || l.private || len(l.entries) != 0 {
		t.Error("private from the network:", l, err)
	}
}

func TestFetchSource(t *testing.T) {
	if f, err := newFetcher("off"); f != nil || err != nil {
		t.Error("off:", f, err)
	}
	if f, err := newFetcher(""); err != nil || f.url != listURL {
		t.Error("default:", err)
	}
	dir := t.TempDir()
	path := filepath.Join(dir, "list.json")
	for _, bad := range []string{"http://example.org/x", path} {
		if _, err := newFetcher(bad); err == nil || !strings.Contains(err.Error(), "METRO_MESH") {
			t.Error(bad, err)
		}
	}
	os.WriteFile(path, []byte(`{"private":true,`+listOf(`"host":"home.example.org","port":47310`)[1:]), 0o600)
	f, err := newFetcher(path)
	if err != nil {
		t.Fatal(err)
	}
	f.lookup = fakeDNS
	l, _, err := f.step()
	if err != nil || !l.private || len(l.entries) != 1 {
		t.Fatal(l, err)
	}
	os.WriteFile(path, []byte("{"), 0o600) // broken later: the last good copy stays
	if l, _, err := f.step(); err == nil || len(l.entries) != 1 {
		t.Error(l, err)
	}
}

func FuzzServers(f *testing.F) {
	f.Add([]byte(goodList))
	for _, bad := range badLists {
		if len(bad) < 1000 {
			f.Add([]byte(bad))
		}
	}
	f.Fuzz(func(t *testing.T, data []byte) {
		l, err := parseServers(data)
		if err != nil {
			return
		}
		if len(data) > maxList || len(l.servers) > maxEntries || len(l.blocked) > maxBlocked {
			t.Fatal("over a limit")
		}
		for _, s := range l.servers {
			if s.Host == "" || len(s.Host) > 253 || s.Port < 1024 || s.Port > 65535 {
				t.Fatalf("bad server %q %d", s.Host, s.Port)
			}
		}
		for _, p := range l.blocked {
			if !p.IsValid() || !p.Addr().Is4() {
				t.Fatal("bad prefix", p)
			}
		}
	})
}
