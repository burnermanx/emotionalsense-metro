package main

import (
	"encoding/binary"
	"math"
	"net/netip"
	"os"
	"strconv"
	"strings"
)

// parseRoute takes the gateway of the default route with the lowest metric from /proc/net/route.
func parseRoute(text string) (gw netip.Addr, ok bool) {
	best := uint64(math.MaxUint64)
	for line := range strings.Lines(text) {
		// Iface Destination Gateway Flags RefCnt Use Metric Mask ...
		f := strings.Fields(line)
		if len(f) < 8 || f[1] != "00000000" || f[7] != "00000000" {
			continue
		}
		hop, err1 := strconv.ParseUint(f[2], 16, 32)
		flags, err2 := strconv.ParseUint(f[3], 16, 32)
		metric, err3 := strconv.ParseUint(f[6], 10, 32)
		if err1 != nil || err2 != nil || err3 != nil || flags&3 != 3 || hop == 0 || metric >= best { // up, with a gateway
			continue
		}
		var a [4]byte
		binary.NativeEndian.PutUint32(a[:], uint32(hop)) // the kernel prints the address as a number
		gw, ok, best = netip.AddrFrom4(a), true, metric
	}
	return gw, ok
}

func defaultGateway(netip.Addr) (netip.Addr, bool) {
	b, err := os.ReadFile("/proc/net/route")
	if err != nil {
		return netip.Addr{}, false
	}
	return parseRoute(string(b))
}
