// Asking the home router to forward the server's UDP port: PCP, NAT-PMP and UPnP. Whatever the
// router answers is hostile input, and nothing it says decides whether the port is open.
package main

import (
	"bufio"
	"bytes"
	"context"
	"crypto/rand"
	"encoding/binary"
	"encoding/xml"
	"errors"
	"fmt"
	"io"
	"log"
	"net"
	"net/http"
	"net/netip"
	"net/url"
	"slices"
	"strconv"
	"strings"
	"sync/atomic"
	"time"
)

const (
	routerLease   = 3600 // seconds
	routerCeiling = 8 * time.Second
	maxSSDP       = 2048
	maxSSDPs      = 16
	maxXML        = 64 << 10
	ruleName      = "metro-server"
)

var (
	errNoRouter = errors.New("no router answered")
	errRefused  = errors.New("the router refused to open the port")
	errConflict = errors.New("the router has this port taken")

	pcpWaits = []time.Duration{250 * time.Millisecond, 500 * time.Millisecond, time.Second}
	pmpWaits = pcpWaits[:2]

	wanServices = []string{
		"urn:schemas-upnp-org:service:WANIPConnection:1",
		"urn:schemas-upnp-org:service:WANIPConnection:2",
		"urn:schemas-upnp-org:service:WANPPPConnection:1",
	}
)

// router is where the questions go; the tests point all of it at the loopback.
type router struct {
	gw, local netip.Addr
	pmp       uint16         // PCP and NAT-PMP port
	ssdp      netip.AddrPort // where the UPnP search goes
}

func homeRouter(gw, local netip.Addr) *router {
	return &router{gw: gw, local: local, pmp: 5351, ssdp: netip.MustParseAddrPort("239.255.255.250:1900")}
}

// mapping is one open rule, with what renewing and deleting it need.
type mapping struct {
	via      string // "pcp", "nat-pmp" or "upnp"
	port     uint16
	nonce    [12]byte // PCP
	control  *url.URL // UPnP
	service  string   // UPnP
	lifetime time.Duration
}

func lifetime(seconds uint32) time.Duration {
	return min(max(time.Duration(seconds)*time.Second, time.Minute), routerLease*time.Second)
}

// better keeps the most useful of what the router said about its own address: a real one, then
// "none" (unspecified), then nothing.
func better(a, b netip.Addr) netip.Addr {
	if !a.IsValid() || (a.IsUnspecified() && b.IsValid()) {
		return b
	}
	return a
}

// open forwards the port with the first protocol that works. The second value is the external
// address the router reports, when it does, even when it refuses.
func (r *router) open(ctx context.Context, port uint16) (mapping, netip.Addr, error) {
	ctx, cancel := context.WithTimeout(ctx, routerCeiling)
	defer cancel()
	var external netip.Addr
	failed := errNoRouter
	for _, try := range []func(context.Context, mapping) (mapping, netip.Addr, error){r.pcp, r.natPMP, r.upnp} {
		m := mapping{port: port}
		rand.Read(m.nonce[:])
		got, ip, err := try(ctx, m)
		external = better(external, ip)
		if err == nil || errors.Is(err, errConflict) {
			return got, external, err
		}
		if errors.Is(err, errRefused) {
			failed = err
		}
	}
	return mapping{}, external, failed
}

// renew asks again for a rule that is open.
func (r *router) renew(ctx context.Context, m mapping) (mapping, netip.Addr, error) {
	ctx, cancel := context.WithTimeout(ctx, routerCeiling)
	defer cancel()
	switch m.via {
	case "pcp":
		return r.pcp(ctx, m)
	case "nat-pmp":
		return r.natPMP(ctx, m)
	}
	return r.upnpAdd(ctx, m)
}

// remove deletes the rule; a router that does not answer lets it expire.
func (r *router) remove(ctx context.Context, m mapping) {
	switch m.via {
	case "pcp":
		r.ask(ctx, r.pcpRequest(m, 0), pcpWaits, func(b []byte) bool {
			_, ok := readPCP(b, m)
			return ok
		})
	case "nat-pmp":
		r.ask(ctx, pmpRequest(m.port, 0, 0), pmpWaits, func(b []byte) bool {
			_, ok := readPMPMap(b, m.port)
			return ok
		})
	case "upnp":
		r.soap(ctx, m, "DeletePortMapping", "NewRemoteHost", "", "NewExternalPort", strconv.Itoa(int(m.port)), "NewProtocol", "UDP")
	}
}

// ask sends a request until accept takes a reply. The socket is connected, so the system drops
// whatever does not come from the router.
func (r *router) ask(ctx context.Context, request []byte, waits []time.Duration, accept func([]byte) bool) bool {
	conn, err := net.DialUDP("udp4", net.UDPAddrFromAddrPort(netip.AddrPortFrom(r.local, 0)),
		net.UDPAddrFromAddrPort(netip.AddrPortFrom(r.gw, r.pmp)))
	if err != nil {
		return false
	}
	defer conn.Close()
	defer context.AfterFunc(ctx, func() { conn.Close() })()
	buf := make([]byte, 1100)
	for _, wait := range waits {
		if _, err := conn.Write(request); err != nil {
			return false
		}
		conn.SetReadDeadline(time.Now().Add(wait))
		for {
			n, err := conn.Read(buf)
			if err != nil {
				break // the wait ran out, or nothing listens there
			}
			if accept(buf[:n]) {
				return true
			}
		}
		if ctx.Err() != nil {
			return false
		}
	}
	return false
}

func (r *router) pcpRequest(m mapping, seconds uint32) []byte {
	b := []byte{2, 1, 0, 0}
	b = binary.BigEndian.AppendUint32(b, seconds)
	me := r.local.As16() // ::ffff:a.b.c.d
	b = append(b, me[:]...)
	b = append(b, m.nonce[:]...)
	b = append(b, 17, 0, 0, 0)
	b = binary.BigEndian.AppendUint16(b, m.port)
	b = binary.BigEndian.AppendUint16(b, m.port)
	none := netip.IPv4Unspecified().As16()
	return append(b, none[:]...)
}

type pcpReply struct {
	oldRouter bool // it speaks only NAT-PMP
	result    byte
	seconds   uint32
	port      uint16
	external  netip.Addr
}

// readPCP takes a reply to the MAP request of m.
func readPCP(b []byte, m mapping) (p pcpReply, ok bool) {
	if len(b) >= 1 && b[0] == 0 {
		return pcpReply{oldRouter: true}, true
	}
	if len(b) != 60 || b[0] != 2 || b[1] != 0x81 || !bytes.Equal(b[24:36], m.nonce[:]) ||
		b[36] != 17 || binary.BigEndian.Uint16(b[40:]) != m.port {
		return p, false
	}
	return pcpReply{
		result:   b[3],
		seconds:  binary.BigEndian.Uint32(b[4:]),
		port:     binary.BigEndian.Uint16(b[42:]),
		external: netip.AddrFrom16([16]byte(b[44:60])).Unmap(),
	}, true
}

func (r *router) pcp(ctx context.Context, m mapping) (mapping, netip.Addr, error) {
	var p pcpReply
	m.via = "pcp"
	if !r.ask(ctx, r.pcpRequest(m, routerLease), pcpWaits, func(b []byte) (ok bool) { p, ok = readPCP(b, m); return }) || p.oldRouter {
		return mapping{}, netip.Addr{}, errNoRouter
	}
	var external netip.Addr
	if p.external.Is4() && !p.external.IsUnspecified() {
		external = p.external
	}
	switch {
	case p.result == 11: // CANNOT_PROVIDE_EXTERNAL
		return mapping{}, external, errConflict
	case p.result != 0:
		return mapping{}, external, errRefused
	case p.port != m.port:
		r.remove(ctx, m)
		return mapping{}, external, errConflict
	}
	m.lifetime = lifetime(p.seconds)
	return m, external, nil
}

func pmpRequest(internal, external uint16, seconds uint32) []byte {
	b := []byte{0, 1, 0, 0}
	b = binary.BigEndian.AppendUint16(b, internal)
	b = binary.BigEndian.AppendUint16(b, external)
	return binary.BigEndian.AppendUint32(b, seconds)
}

// readPMPAddress takes the reply to "what is your external address".
func readPMPAddress(b []byte) (netip.Addr, bool) {
	if len(b) != 12 || b[0] != 0 || b[1] != 128 {
		return netip.Addr{}, false
	}
	ip := netip.AddrFrom4([4]byte(b[8:12]))
	switch result := binary.BigEndian.Uint16(b[2:]); {
	case result == 0, result == 3 && ip.IsUnspecified(): // 3: no address from the provider yet
		return ip, true
	}
	return netip.Addr{}, true
}

type pmpReply struct {
	result  uint16
	port    uint16
	seconds uint32
}

func readPMPMap(b []byte, internal uint16) (p pmpReply, ok bool) {
	if len(b) != 16 || b[0] != 0 || b[1] != 129 || binary.BigEndian.Uint16(b[8:]) != internal {
		return p, false
	}
	return pmpReply{binary.BigEndian.Uint16(b[2:]), binary.BigEndian.Uint16(b[10:]), binary.BigEndian.Uint32(b[12:])}, true
}

func (r *router) natPMP(ctx context.Context, m mapping) (mapping, netip.Addr, error) {
	var external netip.Addr
	if !r.ask(ctx, []byte{0, 0}, pmpWaits, func(b []byte) (ok bool) { external, ok = readPMPAddress(b); return }) {
		return mapping{}, netip.Addr{}, errNoRouter
	}
	var p pmpReply
	if !r.ask(ctx, pmpRequest(m.port, m.port, routerLease), pmpWaits, func(b []byte) (ok bool) { p, ok = readPMPMap(b, m.port); return }) {
		return mapping{}, external, errNoRouter
	}
	m.via = "nat-pmp"
	switch {
	case p.result != 0:
		return mapping{}, external, errRefused
	case p.port != m.port:
		r.remove(ctx, m)
		return mapping{}, external, errConflict
	}
	m.lifetime = lifetime(p.seconds)
	return m, external, nil
}

// onRouter resolves ref and takes it only when it is plain HTTP to the router's own address.
func onRouter(base *url.URL, ref string, gw netip.Addr) (*url.URL, bool) {
	u, err := url.Parse(strings.TrimSpace(ref))
	if err != nil {
		return nil, false
	}
	if base != nil {
		u = base.ResolveReference(u)
	}
	ip, err := netip.ParseAddr(u.Hostname())
	if err != nil || ip != gw || u.Scheme != "http" || u.User != nil || u.Opaque != "" {
		return nil, false
	}
	return u, true
}

// readSSDP returns the LOCATION of a search reply.
func readSSDP(b []byte) (string, bool) {
	res, err := http.ReadResponse(bufio.NewReader(bytes.NewReader(b)), nil)
	if err != nil {
		return "", false
	}
	res.Body.Close()
	location := res.Header.Get("Location")
	return location, res.StatusCode == http.StatusOK && location != ""
}

// readDescription finds the service that forwards ports, at any depth, and its control address.
func readDescription(b []byte, from *url.URL, gw netip.Addr) (service string, control *url.URL, ok bool) {
	d := xml.NewDecoder(bytes.NewReader(b))
	base := from
	for {
		token, err := d.Token()
		if err != nil {
			return "", nil, false
		}
		start, is := token.(xml.StartElement)
		if !is {
			continue
		}
		switch start.Name.Local {
		case "URLBase":
			var v string
			if d.DecodeElement(&v, &start) != nil {
				return "", nil, false
			}
			if v = strings.TrimSpace(v); v != "" {
				if base, ok = onRouter(from, v, gw); !ok {
					return "", nil, false
				}
			}
		case "service":
			var s struct {
				Type    string `xml:"serviceType"`
				Control string `xml:"controlURL"`
			}
			if d.DecodeElement(&s, &start) != nil {
				return "", nil, false
			}
			if i := slices.Index(wanServices, strings.TrimSpace(s.Type)); i >= 0 && s.Control != "" {
				if control, ok = onRouter(base, s.Control, gw); ok {
					return wanServices[i], control, true
				}
			}
		}
	}
}

// readSOAP takes the two things a control reply may say: the external address and the error code.
func readSOAP(b []byte) (external netip.Addr, code int) {
	d := xml.NewDecoder(bytes.NewReader(b))
	for {
		token, err := d.Token()
		if err != nil {
			return external, code
		}
		start, is := token.(xml.StartElement)
		if !is || (start.Name.Local != "NewExternalIPAddress" && start.Name.Local != "errorCode") {
			continue
		}
		var v string
		if d.DecodeElement(&v, &start) != nil {
			return external, code
		}
		v = strings.TrimSpace(v)
		switch {
		case start.Name.Local == "errorCode":
			code, _ = strconv.Atoi(v)
		case v == "":
			external = netip.IPv4Unspecified()
		default:
			if ip, err := netip.ParseAddr(v); err == nil && ip.Is4() {
				external = ip
			}
		}
	}
}

// fetch does one HTTP exchange with the router: no proxy, no redirect, a bounded answer.
func (r *router) fetch(ctx context.Context, method string, u *url.URL, header http.Header, body string) (int, []byte, error) {
	client := &http.Client{
		Timeout: 3 * time.Second,
		Transport: &http.Transport{
			Proxy:                  nil,
			DisableKeepAlives:      true,
			MaxResponseHeaderBytes: 16 << 10,
			DialContext:            (&net.Dialer{LocalAddr: &net.TCPAddr{IP: r.local.AsSlice()}}).DialContext,
		},
		CheckRedirect: func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse },
	}
	req, err := http.NewRequestWithContext(ctx, method, u.String(), strings.NewReader(body))
	if err != nil {
		return 0, nil, err
	}
	for k, v := range header {
		req.Header[k] = v
	}
	res, err := client.Do(req)
	if err != nil {
		return 0, nil, err
	}
	defer res.Body.Close()
	b, err := io.ReadAll(io.LimitReader(res.Body, maxXML+1))
	if err == nil && len(b) > maxXML {
		err = errors.New("answer too long")
	}
	return res.StatusCode, b, err
}

// soap calls one action of the service; args are name, value pairs, with no value needing escapes.
func (r *router) soap(ctx context.Context, m mapping, action string, args ...string) (status int, body []byte, err error) {
	var b strings.Builder
	b.WriteString(`<?xml version="1.0"?>` + "\r\n" +
		`<s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/" s:encodingStyle="http://schemas.xmlsoap.org/soap/encoding/">` +
		`<s:Body><u:` + action + ` xmlns:u="` + m.service + `">`)
	for i := 0; i < len(args); i += 2 {
		b.WriteString("<" + args[i] + ">" + args[i+1] + "</" + args[i] + ">")
	}
	b.WriteString(`</u:` + action + `></s:Body></s:Envelope>`)
	return r.fetch(ctx, http.MethodPost, m.control, http.Header{
		"Content-Type": {`text/xml; charset="utf-8"`},
		"SOAPAction":   {`"` + m.service + "#" + action + `"`},
	}, b.String())
}

// find searches for the router's description of itself and returns where to control it.
func (r *router) find(ctx context.Context) (service string, control *url.URL, ok bool) {
	conn, err := net.ListenUDP("udp4", net.UDPAddrFromAddrPort(netip.AddrPortFrom(r.local, 0)))
	if err != nil {
		return "", nil, false
	}
	defer conn.Close()
	defer context.AfterFunc(ctx, func() { conn.Close() })()
	search := "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 1\r\n" +
		"ST: urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\n\r\n"
	if _, err := conn.WriteToUDPAddrPort([]byte(search), r.ssdp); err != nil {
		return "", nil, false
	}
	conn.SetReadDeadline(time.Now().Add(2 * time.Second))
	buf := make([]byte, maxSSDP+1)
	for range maxSSDPs {
		n, from, err := conn.ReadFromUDPAddrPort(buf)
		if err != nil {
			break
		}
		if from.Addr().Unmap() != r.gw || n > maxSSDP {
			continue
		}
		location, ok := readSSDP(buf[:n])
		if !ok {
			continue
		}
		u, ok := onRouter(nil, location, r.gw)
		if !ok {
			continue
		}
		status, body, err := r.fetch(ctx, http.MethodGet, u, nil, "")
		if err != nil || status != http.StatusOK {
			continue
		}
		if service, control, ok = readDescription(body, u, r.gw); ok {
			return service, control, true
		}
	}
	return "", nil, false
}

func (r *router) upnp(ctx context.Context, m mapping) (mapping, netip.Addr, error) {
	var ok bool
	if m.service, m.control, ok = r.find(ctx); !ok {
		return mapping{}, netip.Addr{}, errNoRouter
	}
	return r.upnpAdd(ctx, m)
}

func (r *router) upnpAdd(ctx context.Context, m mapping) (mapping, netip.Addr, error) {
	m.via = "upnp"
	var external netip.Addr
	if status, body, err := r.soap(ctx, m, "GetExternalIPAddress"); err == nil && status == http.StatusOK {
		external, _ = readSOAP(body)
	}
	port := strconv.Itoa(int(m.port))
	status, body, err := r.soap(ctx, m, "AddPortMapping",
		"NewRemoteHost", "", "NewExternalPort", port, "NewProtocol", "UDP", "NewInternalPort", port,
		"NewInternalClient", r.local.String(), "NewEnabled", "1",
		"NewPortMappingDescription", ruleName, "NewLeaseDuration", strconv.Itoa(routerLease))
	if err == nil && status == http.StatusOK {
		m.lifetime = routerLease * time.Second
		return m, external, nil
	}
	switch _, code := readSOAP(body); code {
	case 718:
		return mapping{}, external, errConflict
	case 725:
		return mapping{}, external, fmt.Errorf("%w: it only takes rules that never expire", errRefused)
	}
	return mapping{}, external, errRefused
}

// routerState is what the conversation with the router came to; external is what it says its own
// address is, when it says.
type routerState struct {
	state    string // "mapped", "refused", "none", "direct" or "off"
	external netip.Addr
}

// portMapper keeps one rule open. Only its goroutine touches it, after the first open; what the
// server reads is latest.
type portMapper struct {
	r      *router
	port   uint16
	m      mapping // m.via is empty when there is no rule
	latest *atomic.Pointer[routerState]
	poke   chan struct{} // renew now
	said   string
}

func newPortMapper(r *router, port uint16, latest *atomic.Pointer[routerState]) *portMapper {
	return &portMapper{r: r, port: port, latest: latest, poke: make(chan struct{}, 1)}
}

func (p *portMapper) publish(err error, external netip.Addr) {
	state := "mapped"
	switch {
	case errors.Is(err, errRefused), errors.Is(err, errConflict):
		state = "refused"
		if why := err.Error(); why != p.said {
			log.Print("router: ", why)
			p.said = why
		}
	case err != nil:
		state = "none"
	}
	p.latest.Store(&routerState{state, external})
}

func (p *portMapper) open(ctx context.Context) error {
	m, external, err := p.r.open(ctx, p.port)
	p.m = m
	p.publish(err, external)
	return err
}

// run renews the rule at half of its time, and starts over every minute while there is none.
func (p *portMapper) run(ctx context.Context) {
	for {
		wait := time.Minute
		if p.m.via != "" {
			wait = min(max(p.m.lifetime/2, time.Minute), 10*time.Minute)
		}
		select {
		case <-ctx.Done():
			return
		case <-p.poke:
		case <-time.After(wait):
		}
		if p.m.via != "" {
			if m, external, err := p.r.renew(ctx, p.m); err == nil {
				p.m = m
				p.publish(nil, external)
				continue
			}
		}
		if ctx.Err() == nil {
			p.open(ctx)
		}
	}
}

// close deletes the rule on the way out.
func (p *portMapper) close() {
	if p.m.via == "" {
		return
	}
	ctx, cancel := context.WithTimeout(context.Background(), 2*time.Second)
	defer cancel()
	p.r.remove(ctx, p.m)
}
