package main

import (
	"crypto/ed25519"
	"crypto/rand"
	"fmt"
	"net"
	"net/netip"
	"slices"
	"strings"
	"testing"
	"time"
)

// served runs a server of a private mesh on loopback that trusts the tester; spoil makes it a bad one
// by rewriting what it receives.
func served(t *testing.T, tester ed25519.PublicKey, version uint16, spoil func(s *server, p []byte, from netip.AddrPort)) (string, string) {
	conn, err := net.ListenUDP("udp4", &net.UDPAddr{IP: net.IPv4(127, 0, 0, 1)})
	if err != nil {
		t.Fatal(err)
	}
	_, priv, _ := ed25519.GenerateKey(rand.Reader)
	s := socketServer(conn, 100, 16000)
	s.mesh = newMesh(priv)
	s.mesh.version = version
	s.mesh.list = netList{private: true}
	s.mesh.trust = map[[32]byte]bool{[32]byte(tester): true}
	done := make(chan struct{})
	go func() {
		defer close(done)
		b := make([]byte, readBuffer)
		for {
			conn.SetReadDeadline(time.Now().Add(100 * time.Millisecond))
			n, from, err := conn.ReadFromUDPAddrPort(b)
			now := time.Now()
			if err == nil {
				from = netip.AddrPortFrom(from.Addr().Unmap(), from.Port())
				if spoil != nil && n >= headerLen {
					spoil(s, b[:n], from)
				}
				s.handle(b[:n], from, now)
			} else if e, ok := err.(net.Error); !ok || !e.Timeout() {
				return
			}
			s.tick(now)
		}
	}()
	t.Cleanup(func() { conn.Close(); <-done })
	return conn.LocalAddr().String(), fmt.Sprintf("%x", priv.Public())
}

func TestCheck(t *testing.T) {
	_, me, _ := ed25519.GenerateKey(rand.Reader)
	tester := me.Public().(ed25519.PublicKey)
	for _, c := range []struct {
		name    string
		tester  ed25519.PublicKey
		version uint16
		spoil   func(*server, []byte, netip.AddrPort)
		bad     []string // the lines that must not be ok
	}{
		{"ours", tester, meshVersion, nil, nil},
		{"private rooms listed", tester, meshVersion, func(_ *server, p []byte, _ netip.AddrPort) {
			if p[5] == kindHost && len(p) > headerLen {
				p[headerLen] &^= optPrivate
			}
		}, []string{"FAIL         a private room"}},
		{"token ignored", tester, meshVersion, func(s *server, p []byte, from netip.AddrPort) {
			if c := s.sessions[from]; c != nil && p[5] == kindPing {
				copy(p[8:headerLen], c.token[:])
			}
		}, []string{"FAIL         a wrong cookie, token"}},
		{"version out", tester, meshVersion + versionWindow + 1, nil, []string{"FAIL         its mesh version",
			"not checked  it signs", "not checked  a room announced", "not checked  an ANNOUNCE"}},
	} {
		t.Run(c.name, func(t *testing.T) {
			t.Parallel()
			address, key := served(t, c.tester, c.version, c.spoil)
			var out strings.Builder
			code, err := runCheck(address, key, me, 2*time.Second, &out)
			var bad []string
			for _, line := range strings.Split(out.String(), "\n") {
				if strings.HasPrefix(line, checkFail) || strings.HasPrefix(line, checkSkipped) {
					bad = append(bad, line)
				}
			}
			slices.Sort(bad)
			slices.Sort(c.bad)
			ok := err == nil && len(bad) == len(c.bad) && (code == 0) == (len(c.bad) == 0)
			for i := 0; ok && i < len(bad); i++ {
				ok = strings.HasPrefix(bad[i], c.bad[i])
			}
			if !ok {
				t.Fatalf("exit %d, %v\n%s", code, err, out.String())
			}
		})
	}
	t.Run("not trusted", func(t *testing.T) {
		t.Parallel()
		_, other, _ := ed25519.GenerateKey(rand.Reader)
		address, key := served(t, other.Public().(ed25519.PublicKey), meshVersion, nil)
		var out strings.Builder
		if code, _ := runCheck(address, key, me, 2*time.Second, &out); code != 1 || strings.Count(out.String(), checkSkipped) != 7 ||
			strings.Contains(out.String(), checkFail) {
			t.Fatalf("exit %d\n%s", code, out.String())
		}
	})
}
