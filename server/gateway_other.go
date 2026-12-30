//go:build !linux && !windows

package main

import "net/netip"

// shortcut: no way to find the router here, so the port is forwarded by hand; macOS would need the
// routing socket.
func defaultGateway(netip.Addr) (netip.Addr, bool) { return netip.Addr{}, false }
