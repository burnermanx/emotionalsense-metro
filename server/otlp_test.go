package main

import (
	"bytes"
	"encoding/json"
	"io"
	"log"
	"net/http"
	"net/http/httptest"
	"os"
	"runtime"
	"strings"
	"sync"
	"testing"
	"time"
)

func exported(st *stats) string { return string(payload(st, "host")) }

func TestMetricsJSON(t *testing.T) {
	st := stats{sessions: 3, rooms: 2, matches: 1, meshServers: 5, meshRooms: 6, maxRooms: 100, maxKbps: 16000, output: 1234.5, memory: 1 << 40,
		goroutines: 7, port: portClosed, cgnat: "yes", packets: [2]uint64{10, 11}, octets: [2]uint64{1 << 62, 13}, drops: drops{auth: 4},
		at: time.Unix(1_800_000_000, 5), started: time.Unix(1_700_000_000, 0)}
	st.refused[errBusy] = 9
	var got struct {
		ResourceMetrics []struct {
			Resource     struct{ Attributes []attribute }
			ScopeMetrics []struct {
				Metrics []struct {
					Name, Unit string
					Gauge      *struct{ DataPoints []point }
					Sum        *struct {
						AggregationTemporality int
						IsMonotonic            bool
						DataPoints             []point
					}
				}
			}
		}
	}
	if err := json.Unmarshal(payload(&st, "host"), &got); err != nil {
		t.Fatal(err)
	}
	r := got.ResourceMetrics[0]
	resource := ""
	for _, a := range r.Resource.Attributes {
		resource += a.Key + "=" + a.Value.StringValue + " "
	}
	if resource != "service.name=metro-server service.version=dev service.instance.id=host " {
		t.Error(resource)
	}
	values := map[string]string{}
	for _, m := range r.ScopeMetrics[0].Metrics {
		points := []point{}
		if m.Gauge != nil {
			points = m.Gauge.DataPoints
		} else {
			if m.Sum.AggregationTemporality != 2 || !m.Sum.IsMonotonic {
				t.Error(m.Name, "is not a cumulative counter")
			}
			points = m.Sum.DataPoints
		}
		for _, p := range points {
			key := m.Name
			for _, a := range p.Attributes {
				key += " " + a.Value.StringValue
			}
			values[key] = p.AsInt
			if p.TimeUnixNano != "1800000000000000005" || (m.Sum != nil && p.StartTimeUnixNano != "1700000000000000000") {
				t.Error(m.Name, p)
			}
		}
	}
	for k, v := range map[string]string{"metro.port cgnat": "1", "metro.sessions": "3", "metro.rooms": "2", "metro.matches": "1",
		"metro.rooms.limit": "100", "metro.mesh.servers": "5", "metro.mesh.rooms": "6", "metro.output.rate": "1234", "metro.output.limit": "16000000",
		"metro.packets in": "10", "metro.packets out": "11", "metro.bytes in": "4611686018427387904",
		"metro.bytes out": "13", "metro.dropped auth": "4", "metro.dropped panics": "0", "metro.dropped blocked": "0", "metro.refused busy": "9",
		"metro.refused edition": "0", "go.memory.used": "1099511627776", "go.goroutine.count": "7"} {
		if values[k] != v {
			t.Errorf("%s = %q, want %s", k, values[k], v)
		}
	}
	if len(values) != 9+2+2+7+7+2 {
		t.Error(len(values), values)
	}
}

type attribute struct {
	Key   string
	Value struct{ StringValue string }
}

type point struct {
	TimeUnixNano, StartTimeUnixNano, AsInt string
	Attributes                             []attribute
}

func TestMetricsURL(t *testing.T) {
	for in, want := range map[string]string{"http://c:4318": "http://c:4318/v1/metrics",
		"https://c.example/otlp/": "https://c.example/otlp/v1/metrics"} {
		if got, err := metricsURL(in); got != want || err != nil {
			t.Error(in, got, err)
		}
	}
	for _, bad := range []string{"c:4318", "ftp://c", "http://", "http://:4318", "::"} {
		if _, err := metricsURL(bad); err == nil {
			t.Error("accepted", bad)
		}
	}
}

type syncBuffer struct {
	mu sync.Mutex
	b  bytes.Buffer
}

func (s *syncBuffer) Write(p []byte) (int, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	return s.b.Write(p)
}

func (s *syncBuffer) String() string {
	s.mu.Lock()
	defer s.mu.Unlock()
	return s.b.String()
}

func TestBadCollector(t *testing.T) {
	var logged syncBuffer
	log.SetOutput(&logged)
	defer log.SetOutput(os.Stderr)
	posts := make(chan string, 1000)
	release := make(chan struct{})
	slow := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		posts <- r.URL.Path
		io.Copy(io.Discard, r.Body)
		select {
		case <-release:
		case <-r.Context().Done():
		}
	}))
	defer slow.Close()
	defer close(release)
	refusing := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		posts <- r.URL.Path
		w.WriteHeader(http.StatusInternalServerError)
	}))
	defer refusing.Close()
	gone := httptest.NewServer(http.NotFoundHandler())
	gone.Close()

	server, s, _ := running(t)
	a, b := dial(t, server), dial(t, server)
	match(a, b)
	before := runtime.NumGoroutine()
	stop := make(chan struct{})
	var wait sync.WaitGroup
	for _, url := range []string{slow.URL, refusing.URL, gone.URL} {
		to, err := metricsURL(url)
		if err != nil {
			t.Fatal(err)
		}
		wait.Add(1)
		go func() { defer wait.Done(); export(&s.latest, to, 10*time.Millisecond, 50*time.Millisecond, stop) }()
	}
	data := packet(kindData, a.token, make([]byte, 100))
	for range 200 { // a second of match, one packet every 5 ms: none may be lost
		a.write(data)
		b.expect(kindData)
		time.Sleep(5 * time.Millisecond)
	}
	// three exporters, and at most a connection's goroutines for each
	if n := runtime.NumGoroutine(); n > before+3*5 {
		t.Errorf("goroutines grew from %d to %d", before, n)
	}
	if len(posts) < 10 {
		t.Error("only", len(posts), "posts")
	}
	if p := <-posts; p != "/v1/metrics" {
		t.Error(p)
	}
	close(stop)
	wait.Wait()
	out := logged.String()
	if n := strings.Count(out, "not taking them"); n != 3 || strings.Contains(out, "127.0.0.1") {
		t.Errorf("%d failure lines:\n%s", n, out)
	}
}

func TestCollectorBack(t *testing.T) {
	var logged syncBuffer
	log.SetOutput(&logged)
	defer log.SetOutput(os.Stderr)
	calls := 0
	done := make(chan struct{})
	up := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		switch calls++; {
		case calls <= 2:
			w.WriteHeader(http.StatusServiceUnavailable)
		case calls == 5:
			close(done)
		}
	}))
	defer up.Close()
	_, s, _ := running(t)
	stop, stopped := make(chan struct{}), make(chan struct{})
	go func() { export(&s.latest, up.URL, 5*time.Millisecond, time.Second, stop); close(stopped) }()
	<-done
	close(stop)
	<-stopped
	if out := logged.String(); strings.Count(out, "not taking") != 1 || strings.Count(out, "is back") != 1 {
		t.Error(out)
	}
}
