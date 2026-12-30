package main

import (
	"context"
	"encoding/binary"
	"errors"
	"io"
	"net"
	"net/http"
	"net/netip"
	"net/url"
	"strings"
	"sync"
	"sync/atomic"
	"testing"
	"time"
)

// fake is a home router on the loopback. A nil answer is silence.
type fake struct {
	pcp, pmp   func(req []byte) []byte
	location   string // what the search replies; empty: no UPnP
	searchFrom string // the address the search reply comes from
	desc       http.HandlerFunc
	control    func(action, body string) (int, string)

	udp, ssdp *net.UDPConn
	strayed   atomic.Int32 // requests that reached the address that is not the router
	mu        sync.Mutex
	seen      [][]byte // PCP and NAT-PMP requests
	actions   []string // UPnP actions, with their bodies
}

const stranger = "127.0.0.2"

func listenOn(t testing.TB, ip string) *net.UDPConn {
	c, err := net.ListenUDP("udp4", &net.UDPAddr{IP: net.ParseIP(ip)})
	if err != nil {
		t.Skip("no second loopback address:", err)
	}
	t.Cleanup(func() { c.Close() })
	return c
}

func serveHTTP(t testing.TB, ip string, h http.Handler) string {
	l, err := net.Listen("tcp4", ip+":0")
	if err != nil {
		t.Skip("no second loopback address:", err)
	}
	s := &http.Server{Handler: h}
	go s.Serve(l)
	t.Cleanup(func() { s.Close() })
	return "http://" + l.Addr().String()
}

// start opens the fake's sockets; spoil may change it before anything is asked.
func start(t *testing.T, f *fake, spoil func(f *fake, base, other string)) *router {
	f.udp, f.ssdp = listenOn(t, "127.0.0.1"), listenOn(t, "127.0.0.1")
	other := serveHTTP(t, stranger, http.HandlerFunc(func(w http.ResponseWriter, _ *http.Request) {
		f.strayed.Add(1)
		io.WriteString(w, description("/ctl"))
	}))
	base := serveHTTP(t, "127.0.0.1", http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if r.Method == http.MethodGet {
			if f.desc != nil {
				f.desc(w, r)
			} else {
				io.WriteString(w, description("/ctl"))
			}
			return
		}
		body, _ := io.ReadAll(r.Body)
		_, action, _ := strings.Cut(strings.Trim(r.Header.Get("SOAPAction"), `"`), "#")
		f.mu.Lock()
		f.actions = append(f.actions, action+" "+string(body))
		f.mu.Unlock()
		status, answer := 200, ""
		if f.control != nil {
			status, answer = f.control(action, string(body))
		}
		w.WriteHeader(status)
		io.WriteString(w, answer)
	}))
	if f.location == "upnp" {
		f.location = base + "/desc.xml"
	}
	if spoil != nil {
		spoil(f, base, other)
	}
	go f.serve()
	return &router{
		gw: netip.MustParseAddr("127.0.0.1"), local: netip.MustParseAddr("127.0.0.1"),
		pmp: f.udp.LocalAddr().(*net.UDPAddr).AddrPort().Port(), ssdp: f.ssdp.LocalAddr().(*net.UDPAddr).AddrPort(),
	}
}

func (f *fake) serve() {
	go func() {
		buf := make([]byte, 2000)
		for {
			_, from, err := f.ssdp.ReadFromUDPAddrPort(buf)
			if err != nil {
				return
			}
			if f.location == "" {
				continue
			}
			out := f.ssdp
			if f.searchFrom != "" {
				c, err := net.ListenUDP("udp4", &net.UDPAddr{IP: net.ParseIP(f.searchFrom)})
				if err != nil {
					continue
				}
				defer c.Close()
				out = c
			}
			out.WriteToUDPAddrPort([]byte("HTTP/1.1 200 OK\r\nLOCATION: "+f.location+"\r\n\r\n"), from)
		}
	}()
	buf := make([]byte, 2000)
	for {
		n, from, err := f.udp.ReadFromUDPAddrPort(buf)
		if err != nil {
			return
		}
		req := append([]byte(nil), buf[:n]...)
		f.mu.Lock()
		f.seen = append(f.seen, req)
		f.mu.Unlock()
		answer := f.pmp
		if req[0] == 2 {
			answer = f.pcp
		}
		if answer != nil {
			if b := answer(req); b != nil {
				f.udp.WriteToUDPAddrPort(b, from)
			}
		}
	}
}

func description(control string) string {
	return `<?xml version="1.0"?><root xmlns="urn:schemas-upnp-org:device-1-0"><device><deviceList><device><deviceList><device>` +
		`<serviceList><service><serviceType>urn:schemas-upnp-org:service:WANIPConnection:1</serviceType>` +
		`<controlURL>` + control + `</controlURL></service></serviceList>` +
		`</device></deviceList></device></deviceList></device></root>`
}

func soapControl(external string, addCode int) func(string, string) (int, string) {
	return func(action, _ string) (int, string) {
		switch {
		case action == "GetExternalIPAddress":
			return 200, `<s:Envelope xmlns:s="x"><s:Body><u:r xmlns:u="y"><NewExternalIPAddress>` + external + `</NewExternalIPAddress></u:r></s:Body></s:Envelope>`
		case action == "AddPortMapping" && addCode != 0:
			return 500, `<s:Envelope xmlns:s="x"><s:Body><s:Fault><detail><UPnPError><errorCode>` + itoa(addCode) + `</errorCode></UPnPError></detail></s:Fault></s:Body></s:Envelope>`
		}
		return 200, ""
	}
}

func itoa(n int) string {
	return string([]byte{'0' + byte(n/100), '0' + byte(n/10%10), '0' + byte(n%10)})
}

// pcpAnswer replies to a MAP request with the given result, lifetime, port shift and address.
func pcpAnswer(result byte, seconds uint32, shift uint16, external string) func([]byte) []byte {
	return func(req []byte) []byte {
		if len(req) != 60 {
			return nil
		}
		b := make([]byte, 60)
		b[0], b[1], b[3] = 2, 0x81, result
		binary.BigEndian.PutUint32(b[4:], seconds)
		copy(b[24:], req[24:])
		binary.BigEndian.PutUint16(b[42:], binary.BigEndian.Uint16(req[42:])+shift)
		if external != "" {
			ip := netip.MustParseAddr(external).As16()
			copy(b[44:], ip[:])
		}
		return b
	}
}

func pmpAnswer(result uint16, seconds uint32, shift uint16, external string) func([]byte) []byte {
	return func(req []byte) []byte {
		switch {
		case req[0] == 2:
			return []byte{0, 0x81, 0, 1, 0, 0, 0, 0}
		case len(req) == 2:
			ip := netip.MustParseAddr(external).As4()
			return append([]byte{0, 128, 0, 0, 0, 0, 0, 1}, ip[:]...)
		}
		b := []byte{0, 129, byte(result >> 8), byte(result), 0, 0, 0, 1}
		b = append(b, req[4:6]...)
		b = binary.BigEndian.AppendUint16(b, binary.BigEndian.Uint16(req[6:])+shift)
		return binary.BigEndian.AppendUint32(b, seconds)
	}
}

func TestRouter(t *testing.T) {
	upnp := func(external string, code int) *fake {
		return &fake{location: "upnp", control: soapControl(external, code)}
	}
	const public = "203.0.114.9"
	long := strings.Repeat(" ", 1<<20)
	cases := []struct {
		name     string
		fake     *fake
		spoil    func(f *fake, base, other string)
		via      string
		err      error
		external string
		lifetime time.Duration
	}{
		{name: "pcp", fake: &fake{pcp: pcpAnswer(0, 3600, 0, public)}, via: "pcp", external: public, lifetime: time.Hour},
		{name: "nat-pmp", fake: &fake{pmp: pmpAnswer(0, 600, 0, public)}, via: "nat-pmp", external: public, lifetime: 10 * time.Minute},
		{name: "upnp", fake: upnp(public, 0), via: "upnp", external: public, lifetime: time.Hour},
		{name: "mute", fake: &fake{}, err: errNoRouter},
		{name: "pcp refused", fake: &fake{pcp: pcpAnswer(2, 3600, 0, "")}, err: errRefused},
		{name: "nat-pmp refused", fake: &fake{pmp: pmpAnswer(2, 3600, 0, "100.64.0.2")}, err: errRefused, external: "100.64.0.2"},
		{name: "pcp other port", fake: &fake{pcp: pcpAnswer(0, 3600, 1, public)}, err: errConflict, external: public},
		{name: "pcp cannot provide", fake: &fake{pcp: pcpAnswer(11, 30, 0, "")}, err: errConflict},
		{name: "nat-pmp other port", fake: &fake{pmp: pmpAnswer(0, 3600, 1, public)}, err: errConflict, external: public},
		{name: "upnp 718", fake: upnp(public, 718), err: errConflict, external: public},
		{name: "upnp 725", fake: upnp(public, 725), err: errRefused, external: public},
		{name: "upnp 501", fake: upnp("100.64.0.2", 501), err: errRefused, external: "100.64.0.2"},
		{name: "upnp no address", fake: upnp("0.0.0.0", 501), err: errRefused, external: "0.0.0.0"},
		{name: "upnp empty address", fake: upnp("", 0), via: "upnp", external: "0.0.0.0", lifetime: time.Hour},
		{name: "lifetime 0", fake: &fake{pcp: pcpAnswer(0, 0, 0, public)}, via: "pcp", external: public, lifetime: time.Minute},
		{name: "lifetime max", fake: &fake{pmp: pmpAnswer(0, 0xffffffff, 0, public)}, via: "nat-pmp", external: public, lifetime: time.Hour},
		{name: "another nonce", fake: &fake{pcp: func(req []byte) []byte {
			b := pcpAnswer(0, 3600, 0, public)(req)
			b[24]++
			return b
		}}, err: errNoRouter},
		{name: "reply from elsewhere", fake: upnp(public, 0), err: errNoRouter,
			spoil: func(f *fake, _, _ string) { f.searchFrom = stranger }},
		{name: "location elsewhere", fake: upnp(public, 0), err: errNoRouter,
			spoil: func(f *fake, _, other string) { f.location = other + "/desc.xml" }},
		{name: "location by name", fake: upnp(public, 0), err: errNoRouter,
			spoil: func(f *fake, base, _ string) { f.location = strings.Replace(base, "127.0.0.1", "localhost", 1) }},
		{name: "control elsewhere", fake: upnp(public, 0), err: errNoRouter, spoil: func(f *fake, _, other string) {
			f.desc = func(w http.ResponseWriter, _ *http.Request) { io.WriteString(w, description(other+"/ctl")) }
		}},
		{name: "control scheme-relative", fake: upnp(public, 0), err: errNoRouter, spoil: func(f *fake, _, other string) {
			f.desc = func(w http.ResponseWriter, _ *http.Request) {
				io.WriteString(w, description(strings.TrimPrefix(other, "http:")+"/ctl"))
			}
		}},
		{name: "base elsewhere", fake: upnp(public, 0), err: errNoRouter, spoil: func(f *fake, _, other string) {
			f.desc = func(w http.ResponseWriter, _ *http.Request) {
				io.WriteString(w, strings.Replace(description("ctl"), "<device>", "<URLBase>"+other+"/</URLBase><device>", 1))
			}
		}},
		{name: "redirect", fake: upnp(public, 0), err: errNoRouter, spoil: func(f *fake, _, other string) {
			f.desc = func(w http.ResponseWriter, r *http.Request) { http.Redirect(w, r, other+"/desc.xml", http.StatusFound) }
		}},
		{name: "1 MiB", fake: upnp(public, 0), err: errNoRouter, spoil: func(f *fake, _, _ string) {
			f.desc = func(w http.ResponseWriter, _ *http.Request) { io.WriteString(w, description("/ctl")+long) }
		}},
		{name: "never ends", fake: upnp(public, 0), err: errNoRouter, spoil: func(f *fake, _, _ string) {
			f.desc = func(w http.ResponseWriter, r *http.Request) {
				w.(http.Flusher).Flush()
				<-r.Context().Done()
			}
		}},
	}
	var all sync.WaitGroup // t.Parallel would run only as many at once as there are CPUs
	defer all.Wait()
	for _, c := range cases {
		all.Go(func() {
			t.Run(c.name, func(t *testing.T) {
				r := start(t, c.fake, c.spoil)
				began := time.Now()
				m, external, err := r.open(context.Background(), 30000)
				if d := time.Since(began); d > routerCeiling+time.Second {
					t.Error("took", d)
				}
				got := ""
				if external.IsValid() {
					got = external.String()
				}
				if m.via != c.via || !errors.Is(err, c.err) || got != c.external || m.lifetime != c.lifetime {
					t.Errorf("via %q, %v, external %q, %v; want %q, %v, %q, %v", m.via, err, got, m.lifetime, c.via, c.err, c.external, c.lifetime)
				}
				if n := c.fake.strayed.Load(); n != 0 {
					t.Error(n, "requests to an address that is not the router's")
				}
			})
		})
	}
}

// TestRouterRule renews and deletes what was opened, with what the router needs to find it.
func TestRouterRule(t *testing.T) {
	const public = "203.0.114.9"
	for _, f := range []*fake{
		{pcp: pcpAnswer(0, 3600, 0, public)},
		{pmp: pmpAnswer(0, 3600, 0, public)},
		{location: "upnp", control: soapControl(public, 0)},
	} {
		r := start(t, f, nil)
		ctx := context.Background()
		m, _, err := r.open(ctx, 30000)
		if err != nil {
			t.Fatal(err)
		}
		if _, _, err := r.renew(ctx, m); err != nil {
			t.Fatal(m.via, err)
		}
		r.remove(ctx, m)
		f.mu.Lock()
		switch m.via {
		case "pcp":
			last := f.seen[len(f.seen)-1]
			for _, req := range f.seen {
				if string(req[24:36]) != string(m.nonce[:]) {
					t.Error("pcp: the nonce changed")
				}
			}
			if binary.BigEndian.Uint32(last[4:]) != 0 {
				t.Error("pcp: the delete has a lifetime")
			}
		case "nat-pmp":
			if last := f.seen[len(f.seen)-1]; string(last) != string(pmpRequest(30000, 0, 0)) {
				t.Errorf("nat-pmp delete: %x", last)
			}
		case "upnp":
			last := f.actions[len(f.actions)-1]
			if !strings.HasPrefix(last, "DeletePortMapping ") || !strings.Contains(last, "<NewExternalPort>30000</NewExternalPort><NewProtocol>UDP<") {
				t.Error("upnp delete:", last)
			}
		}
		f.mu.Unlock()
	}
}

// FuzzRouter feeds every reader of what a router says.
func FuzzRouter(f *testing.F) {
	m := mapping{port: 30000}
	req := (&router{local: netip.MustParseAddr("192.168.1.2")}).pcpRequest(m, routerLease)
	f.Add(pcpAnswer(0, 3600, 0, "203.0.114.9")(req))
	f.Add(pmpAnswer(0, 3600, 0, "203.0.114.9")([]byte{0, 0}))
	f.Add(pmpAnswer(0, 3600, 0, "203.0.114.9")(pmpRequest(30000, 30000, 1)))
	f.Add([]byte("HTTP/1.1 200 OK\r\nLOCATION: http://192.168.1.1:5000/d.xml\r\n\r\n"))
	f.Add([]byte(description("http://192.168.1.1/ctl")))
	f.Add([]byte("<URLBase>http://192.168.1.1/a/</URLBase>" + description("../c")))
	_, fault := soapControl("", 718)("AddPortMapping", "")
	f.Add([]byte(fault))
	gw := netip.MustParseAddr("192.168.1.1")
	from, _ := url.Parse("http://192.168.1.1:5000/d.xml")
	onlyRouter := func(t *testing.T, u *url.URL) {
		if u.Scheme != "http" || u.Hostname() != gw.String() || u.User != nil {
			t.Fatal("off the router:", u)
		}
	}
	f.Fuzz(func(t *testing.T, b []byte) {
		readPCP(b, m)
		readPMPAddress(b)
		readPMPMap(b, m.port)
		readSOAP(b)
		if location, ok := readSSDP(b); ok {
			if u, ok := onRouter(nil, location, gw); ok {
				onlyRouter(t, u)
			}
		}
		if u, ok := onRouter(from, string(b), gw); ok {
			onlyRouter(t, u)
		}
		if _, u, ok := readDescription(b, from, gw); ok {
			onlyRouter(t, u)
		}
	})
}
