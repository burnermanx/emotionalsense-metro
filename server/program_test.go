package main

import (
	"bytes"
	"flag"
	"fmt"
	"net/netip"
	"os/exec"
	"strings"
	"syscall"
	"testing"
	"time"
)

var bin = flag.String("bin", "", "the built server, for TestProgram")

func TestProgram(t *testing.T) {
	if *bin == "" {
		t.Skip("no -bin")
	}
	for _, bad := range []string{"METRO_MAX_ROOMS=0", "METRO_MAX_KBPS=x", "METRO_LISTEN=nonsense", "OTEL_EXPORTER_OTLP_ENDPOINT=nonsense", "METRO_ROUTER=banana"} {
		cmd := exec.Command(*bin)
		cmd.Env = []string{"METRO_ROUTER=off", bad}
		out, err := cmd.CombinedOutput()
		name, _, _ := strings.Cut(bad, "=")
		if err == nil || !strings.Contains(string(out), name) {
			t.Errorf("%s: %v %s", bad, err, out)
		}
		t.Logf("%s -> %v: %s", bad, err, out)
	}
	run := func(want int, args ...string) string {
		cmd := exec.Command(*bin, args...)
		cmd.Env = []string{}
		out, _ := cmd.CombinedOutput()
		if code := cmd.ProcessState.ExitCode(); code != want {
			t.Errorf("%v: exit %d, want %d: %s", args, code, want, out)
		}
		return string(out)
	}
	run(1, "status") // no server
	run(2, "bogus")
	run(2, "status", "now")
	var log bytes.Buffer
	cmd := exec.Command(*bin)
	cmd.Env = []string{"METRO_MESH=off", "METRO_ROUTER=off"} // the test must not ask GitHub for the list, nor a router
	cmd.Stderr = &log                                        // read only after Wait
	if err := cmd.Start(); err != nil {
		t.Fatal(err)
	}
	defer cmd.Process.Kill()
	c := dial(t, netip.MustParseAddrPort("127.0.0.1:47310"))
	nonce := nonceOf(1)
	reply := make([]byte, 2048)
	n := 0
	for i := 0; i < 50 && n == 0; i++ { // until it is up
		c.conn.WriteToUDPAddrPort(packet(kindHello, nonce, make([]byte, 16)), c.server)
		c.conn.SetReadDeadline(time.Now().Add(100 * time.Millisecond))
		n, _, _ = c.conn.ReadFromUDPAddrPort(reply)
	}
	if n != 40 || reply[5] != kindChallenge {
		t.Fatalf("no CHALLENGE: %x", reply[:n])
	}
	for { // drop replies to repeated HELLOs
		c.conn.SetReadDeadline(time.Now().Add(100 * time.Millisecond))
		if _, _, err := c.conn.ReadFromUDPAddrPort(reply); err != nil {
			break
		}
	}
	c.conn.SetDeadline(time.Now().Add(10 * time.Second))
	d := dial(t, c.server)
	match(c, d)                         // so the minute log has something that could leak
	time.Sleep(1500 * time.Millisecond) // a snapshot with the match
	text := run(0, "status")
	if !strings.Contains(text, "matches 1\n") {
		t.Error(text)
	}
	t.Log(text)
	if err := cmd.Process.Signal(syscall.SIGTERM); err != nil {
		t.Fatal(err)
	}
	if err := cmd.Wait(); err != nil {
		t.Fatalf("exit after SIGTERM: %v", err)
	}
	t.Logf("exit 0 after SIGTERM, log:\n%s", log.String())
	for _, secret := range []string{"127.0.0.1", string(c.token), fmt.Sprintf("%x", c.token)} {
		if strings.Contains(log.String(), secret) {
			t.Errorf("log carries %q", secret)
		}
	}
}
