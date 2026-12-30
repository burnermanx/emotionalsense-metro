package main

import "testing"

func TestParseRoute(t *testing.T) {
	const head = "Iface\tDestination\tGateway \tFlags\tRefCnt\tUse\tMetric\tMask\t\tMTU\tWindow\tIRTT\n"
	for _, c := range []struct{ routes, want string }{
		{"", ""},
		{"eth0\t0007A8C0\t00000000\t0001\t0\t0\t0\t00FFFFFF\t0\t0\t0\n", ""},              // local only
		{"tun0\t00000000\t00000000\t0001\t0\t0\t0\t00000000\t0\t0\t0\n", ""},              // no gateway
		{"eth0\t00000000\t0107A8C0\t0003\t0\t0\t100\t00000000\t0\t0\t0\n", "192.168.7.1"}, // one
		{"wlan0\t00000000\t0100000A\t0003\t0\t0\t600\t00000000\t0\t0\t0\n" + // lowest metric
			"eth0\t00000000\t0107A8C0\t0003\t0\t0\t100\t00000000\t0\t0\t0\n", "192.168.7.1"},
		{"eth0\t00000000\t0107A8C0\t0002\t0\t0\t0\t00000000\t0\t0\t0\n", ""}, // down
		{"eth0\t00000000\tzz\t0003\t0\t0\t0\t00000000\n", ""},
	} {
		gw, ok := parseRoute(head + c.routes)
		if ok != (c.want != "") || ok && gw.String() != c.want {
			t.Errorf("%q: %v %v", c.routes, gw, ok)
		}
	}
}
