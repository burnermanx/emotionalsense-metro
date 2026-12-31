package main

import (
	"context"
	"encoding/binary"
	"net"
	"net/netip"
	"os"
	"os/exec"
	"path/filepath"
	"strconv"
	"strings"
	"sync/atomic"
	"testing"
	"time"
)

func TestPort(t *testing.T) {
	path := filepath.Join(t.TempDir(), "metro-server", "port")
	p, drawn := choosePort(path, nil)
	if !drawn || p < portMin || p > portMax {
		t.Fatal(p, drawn)
	}
	if again, _ := choosePort(path, nil); again != p {
		t.Error("not kept:", p, again)
	}
	for _, bad := range []string{"", "x", "80", "70000", "-1"} {
		os.WriteFile(path, []byte(bad), 0o600)
		p, drawn := choosePort(path, nil)
		if kept, ok := readPort(path); !drawn || p < portMin || !ok || kept != p {
			t.Error(bad, p, drawn)
		}
	}
	os.WriteFile(path, []byte("5000\r\n"), 0o600) // chosen by hand
	if p, _ := choosePort(path, nil); p != 5000 {
		t.Error(p)
	}
	// nowhere to write: the parent is a file
	if p, drawn := choosePort(filepath.Join(path, "x", "port"), nil); p != fallbackPort || drawn {
		t.Error("unwritable:", p, drawn)
	}
	if os.Getuid() > 0 { // root reads and writes anything
		os.Chmod(path, 0)
		if p, drawn := choosePort(path, nil); p != fallbackPort || drawn {
			t.Error("no permission:", p, drawn)
		}
	}
}

// TestPortTaken draws again when the port is taken here or in the router, and only then.
func TestPortTaken(t *testing.T) {
	t.Setenv("XDG_CONFIG_HOME", t.TempDir())
	path, err := portFile()
	if err != nil || !strings.HasPrefix(path, os.Getenv("XDG_CONFIG_HOME")) {
		t.Skip("the configuration folder is not ours to redirect here")
	}
	busy := listenOn(t, "0.0.0.0")
	port := busy.LocalAddr().(*net.UDPAddr).AddrPort().Port()
	savePort(path, port)
	var routed atomic.Pointer[routerState]
	c := config{listen: ":47310", noRouter: true}
	conn, _, err := openPort(context.Background(), &c, &routed)
	if err != nil {
		t.Fatal(err)
	}
	got := conn.LocalAddr().(*net.UDPAddr).AddrPort().Port()
	conn.Close()
	if kept, _ := readPort(path); got == port || kept != got || routed.Load().state != "off" {
		t.Error("busy:", port, got, kept)
	}
	fixed := config{listen: busy.LocalAddr().String(), fixed: true, noRouter: true}
	if _, _, err := openPort(context.Background(), &fixed, &routed); err == nil {
		t.Error("a fixed port that is busy")
	}

	// the router has the first port taken
	first := got
	f := &fake{}
	f.pcp = func(req []byte) []byte {
		shift := uint16(0)
		if binary.BigEndian.Uint16(req[40:]) == first {
			shift = 1
		}
		return pcpAnswer(0, 3600, shift, "203.0.114.9")(req)
	}
	r := start(t, f, nil)
	real := findRouter
	defer func() { findRouter = real }()
	findRouter = func(config, netip.Addr) (*router, string) { return r, "" }
	for _, c := range []config{{listen: ":47310"}, {listen: "0.0.0.0:" + strconv.Itoa(int(first)), fixed: true}} {
		savePort(path, first)
		conn, pm, err := openPort(context.Background(), &c, &routed)
		if err != nil {
			t.Fatal(err)
		}
		got := conn.LocalAddr().(*net.UDPAddr).AddrPort().Port()
		pm.close()
		conn.Close()
		want := "mapped"
		if c.fixed {
			want = "refused"
		}
		if (got == first) != c.fixed || routed.Load().state != want {
			t.Error("conflict:", c.fixed, got, routed.Load().state)
		}
	}
}

// TestPortProgram: the built program draws a port, keeps it, and "status" finds it without writing.
func TestPortProgram(t *testing.T) {
	if *bin == "" {
		t.Skip("no -bin")
	}
	home := t.TempDir()
	env := []string{"HOME=" + home, "METRO_MESH=off", "METRO_ROUTER=off", "TMPDIR=" + t.TempDir()}
	status := func() int {
		cmd := exec.Command(*bin, "status")
		cmd.Env = env
		cmd.Run()
		return cmd.ProcessState.ExitCode()
	}
	path := filepath.Join(home, ".config", "metro-server", "port")
	if status() != 1 {
		t.Error("status without a server")
	}
	if _, err := os.Stat(path); err == nil {
		t.Error("status wrote the port")
	}
	var ports []uint16
	for range 2 {
		cmd := exec.Command(*bin)
		cmd.Env = env
		if err := cmd.Start(); err != nil {
			t.Fatal(err)
		}
		defer cmd.Process.Kill()
		up := false
		for i := 0; i < 50 && !up; i++ {
			time.Sleep(100 * time.Millisecond)
			up = status() == 0
		}
		p, ok := readPort(path)
		if !up || !ok || p < portMin || p > portMax {
			t.Fatal("up", up, "port", p)
		}
		ports = append(ports, p)
		cmd.Process.Signal(os.Interrupt)
		if err := cmd.Wait(); err != nil {
			t.Error(err)
		}
	}
	if ports[0] != ports[1] {
		t.Error("another port after a restart:", ports)
	}
}
