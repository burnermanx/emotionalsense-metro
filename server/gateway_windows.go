package main

import (
	"bytes"
	"encoding/binary"
	"math/bits"
	"net/netip"
	"syscall"
	"unsafe"
)

// defaultGateway is the gateway of the adapter that has the outgoing address, in its subnet.
func defaultGateway(outgoing netip.Addr) (netip.Addr, bool) {
	size := uint32(16 << 10)
	for range 2 {
		buf := make([]uint64, size/8+1) // aligned for the structures
		first := (*syscall.IpAdapterInfo)(unsafe.Pointer(&buf[0]))
		switch err := syscall.GetAdaptersInfo(first, &size); err {
		case syscall.ERROR_BUFFER_OVERFLOW: // size now says how much
			continue
		case nil:
		default:
			return netip.Addr{}, false
		}
		for a := first; a != nil; a = a.Next {
			for ip := &a.IpAddressList; ip != nil; ip = ip.Next {
				if address(ip.IpAddress.String[:]) != outgoing {
					continue
				}
				mask := address(ip.IpMask.String[:])
				if !mask.Is4() {
					continue
				}
				four := mask.As4()
				subnet := netip.PrefixFrom(outgoing, bits.OnesCount32(binary.BigEndian.Uint32(four[:])))
				for g := &a.GatewayList; g != nil; g = g.Next {
					if gw := address(g.IpAddress.String[:]); gw.IsValid() && !gw.IsUnspecified() && subnet.Contains(gw) {
						return gw, true
					}
				}
			}
		}
		break
	}
	return netip.Addr{}, false
}

// address reads a NUL-terminated address; invalid when it is not one.
func address(b []byte) netip.Addr {
	if i := bytes.IndexByte(b, 0); i >= 0 {
		b = b[:i]
	}
	a, _ := netip.ParseAddr(string(b))
	return a
}
