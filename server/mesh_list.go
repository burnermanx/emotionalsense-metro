// The server list: servers.json from GitHub, another URL or a local file. See MESH.md.
// Only this file runs outside the server's goroutine; it hands over finished lists.
package main

import (
	"context"
	_ "embed"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"log"
	"net"
	"net/http"
	"net/netip"
	"os"
	"slices"
	"strings"
	"time"
)

//go:embed servers.json
var embeddedList []byte

const (
	listURL     = "https://raw.githubusercontent.com/burnermanx/emotionalsense-metro/main/server/servers.json"
	maxList     = 64 << 10
	maxEntries  = 32
	maxBlocked  = 1024
	listTimeout = 10 * time.Second
	listRefresh = 30 * time.Minute
	listRetry   = time.Minute // doubles up to listRefresh
)

type hostPort struct {
	Host string `json:"host"`
	Port int    `json:"port"`
	Key  string `json:"key"` // the server's ed25519 public key, 64 hex digits
}

type listFile struct {
	servers []hostPort
	blocked []netip.Prefix
	private bool // only honoured from a local file
}

// keys are the approved servers of a list that parseServers took.
func (l listFile) keys() map[[32]byte]bool {
	out := map[[32]byte]bool{}
	for _, s := range l.servers {
		if k, ok := parseKey(s.Key); ok {
			out[k] = true
		}
	}
	return out
}

func parseKey(s string) (k [32]byte, ok bool) {
	b, err := hex.DecodeString(s)
	if err != nil || len(b) != len(k) {
		return k, false
	}
	return [32]byte(b), true
}

// netList is a list ready for the mesh: names resolved and addresses checked.
type netList struct {
	entries []netip.AddrPort
	blocked []netip.Prefix
	private bool
	keys    map[[32]byte]bool // the approved servers, resolved or not
	read    bool              // this is what the source says now, not a copy kept after a failure
}

func (l netList) blocks(ip netip.Addr) bool { return blocks(l.blocked, ip) }

func blocks(list []netip.Prefix, ip netip.Addr) bool {
	return slices.ContainsFunc(list, func(p netip.Prefix) bool { return p.Contains(ip) })
}

// parseBlocked reads one IPv4 address or range.
func parseBlocked(b string) (netip.Prefix, error) {
	p, err := netip.ParsePrefix(b)
	if a, e := netip.ParseAddr(b); e == nil {
		p, err = netip.PrefixFrom(a, a.BitLen()), nil
	}
	if err != nil || !p.Addr().Is4() {
		return p, fmt.Errorf("bad blocked address %q", b)
	}
	return p.Masked(), nil
}

// parseServers takes the whole file or none of it. Unknown fields are ignored, so the format can grow.
func parseServers(data []byte) (l listFile, err error) {
	if len(data) > maxList {
		return l, errors.New("list over 64 KiB")
	}
	var f struct {
		Format  int        `json:"format"`
		Servers []hostPort `json:"servers"`
		Blocked []string   `json:"blocked"`
		Private bool       `json:"private"`
	}
	if err := json.Unmarshal(data, &f); err != nil {
		return l, err
	}
	switch {
	case f.Format != 1:
		return l, fmt.Errorf("format %d, want 1", f.Format)
	case len(f.Servers) > maxEntries:
		return l, fmt.Errorf("%d servers, at most %d", len(f.Servers), maxEntries)
	case len(f.Blocked) > maxBlocked:
		return l, fmt.Errorf("%d blocked, at most %d", len(f.Blocked), maxBlocked)
	}
	for _, s := range f.Servers {
		if s.Host == "" || len(s.Host) > 253 || strings.Trim(s.Host, "abcdefghijklmnopqrstuvwxyz0123456789.-") != "" {
			return l, fmt.Errorf("bad host %q", s.Host)
		}
		if s.Port < 1024 || s.Port > 65535 {
			return l, fmt.Errorf("port %d, want 1024 to 65535", s.Port)
		}
	}
	keys, prefixes := map[[32]byte]bool{}, map[string]bool{}
	for _, s := range f.Servers {
		k, ok := parseKey(s.Key)
		if !ok {
			return l, fmt.Errorf("%q: the key must be 64 hex digits", s.Host)
		}
		// two keys with one prefix would give two servers the same codes; a repeated key is one of them
		if keys[k] || prefixes[codePrefix(k[:])] {
			return l, fmt.Errorf("%q: key or code prefix used twice", s.Host)
		}
		keys[k], prefixes[codePrefix(k[:])] = true, true
	}
	for _, b := range f.Blocked {
		p, err := parseBlocked(b)
		if err != nil {
			return l, err
		}
		l.blocked = append(l.blocked, p)
	}
	l.servers, l.private = f.Servers, f.Private
	return l, nil
}

func prefixes(s ...string) (p []netip.Prefix) {
	for _, x := range s {
		p = append(p, netip.MustParsePrefix(x))
	}
	return
}

var (
	neverAllowed = prefixes("0.0.0.0/8", "224.0.0.0/4", "240.0.0.0/4", "169.254.0.0/16", "100.64.0.0/10",
		"192.0.0.0/24", "192.0.2.0/24", "198.18.0.0/15", "198.51.100.0/24", "203.0.113.0/24")
	privateOnly = prefixes("10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16", "127.0.0.0/8")
)

// allowed says whether the mesh may send to (or take a neighbour from) this address.
func allowed(a netip.AddrPort, private bool) bool {
	ip := a.Addr()
	in := func(p netip.Prefix) bool { return p.Contains(ip) }
	return ip.Is4() && a.Port() >= 1024 && !slices.ContainsFunc(neverAllowed, in) &&
		(private || !slices.ContainsFunc(privateOnly, in))
}

type fetcher struct {
	url, path string // one of the two
	client    *http.Client
	lookup    func(ctx context.Context, host string) ([]netip.Addr, error)
	last      listFile // the last good copy; at first the embedded one
	retry     time.Duration
}

// newFetcher reads METRO_MESH; nil with no error means "off". A local file is read at once, so a bad
// one stops the program.
func newFetcher(value string) (*fetcher, error) {
	f := &fetcher{
		client: &http.Client{Timeout: listTimeout,
			CheckRedirect: func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse }},
		lookup: func(ctx context.Context, host string) ([]netip.Addr, error) {
			return net.DefaultResolver.LookupNetIP(ctx, "ip4", host)
		},
	}
	switch lower := strings.ToLower(value); {
	case value == "off":
		return nil, nil
	case value == "":
		f.url = listURL
	case strings.HasPrefix(lower, "https://"):
		f.url = value
	case strings.HasPrefix(lower, "http://"):
		return nil, fmt.Errorf("METRO_MESH=%q: only https", value)
	default:
		f.path = value
		if _, err := f.load(); err != nil {
			return nil, fmt.Errorf("METRO_MESH=%q: %w", value, err)
		}
		return f, nil
	}
	f.last, _ = parseServers(embeddedList) // checked by TestServersFile
	return f, nil
}

func (f *fetcher) read() ([]byte, error) {
	var r io.ReadCloser
	if f.path != "" {
		file, err := os.Open(f.path)
		if err != nil {
			return nil, err
		}
		r = file
	} else {
		res, err := f.client.Get(f.url)
		if err != nil {
			return nil, err
		}
		if res.StatusCode != http.StatusOK {
			res.Body.Close()
			return nil, fmt.Errorf("HTTP %d", res.StatusCode)
		}
		r = res.Body
	}
	defer r.Close()
	return io.ReadAll(io.LimitReader(r, maxList+1)) // one more, so parseServers refuses a longer one
}

// load replaces the last good copy, or keeps it and says why.
func (f *fetcher) load() (listFile, error) {
	data, err := f.read()
	if err != nil {
		return f.last, err
	}
	l, err := parseServers(data)
	if err != nil {
		return f.last, err
	}
	l.private = l.private && f.path != ""
	f.last = l
	return l, nil
}

// step loads and resolves once; wait is the time to the next one.
func (f *fetcher) step() (out netList, wait time.Duration, err error) {
	l, err := f.load()
	if err != nil {
		f.retry = min(max(listRetry, 2*f.retry), listRefresh)
		wait = f.retry
	} else {
		f.retry, wait = 0, listRefresh
	}
	out.blocked, out.private, out.keys, out.read = l.blocked, l.private, l.keys(), err == nil
	ctx, cancel := context.WithTimeout(context.Background(), listTimeout)
	defer cancel()
	for _, s := range l.servers {
		ips, _ := f.lookup(ctx, s.Host) // a name that does not resolve now is tried at the next read
		for _, ip := range ips {
			if a := netip.AddrPortFrom(ip.Unmap(), uint16(s.Port)); allowed(a, l.private) {
				out.entries = append(out.entries, a)
				break
			}
		}
	}
	return out, wait, err
}

// run hands a list to the mesh at once and after every read. It never ends.
func (f *fetcher) run(updates chan<- netList) {
	failing := false
	for {
		l, wait, err := f.step()
		if (err != nil) != failing {
			failing = err != nil
			if failing {
				log.Print("mesh: could not read the server list, keeping the last good one") // no address in the log
			}
		}
		updates <- l
		time.Sleep(wait)
	}
}
