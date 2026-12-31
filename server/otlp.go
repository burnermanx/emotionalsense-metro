// Metrics by OTLP over HTTP, written by hand: the standard library only.
package main

import (
	"bytes"
	"encoding/json"
	"errors"
	"io"
	"log"
	"net/http"
	"net/url"
	"os"
	"strconv"
	"sync/atomic"
	"time"
)

const (
	exportEvery   = 15 * time.Second
	exportTimeout = 5 * time.Second
)

// metricsURL checks OTEL_EXPORTER_OTLP_ENDPOINT and returns where metrics go.
func metricsURL(endpoint string) (string, error) {
	u, err := url.Parse(endpoint)
	if err != nil || (u.Scheme != "http" && u.Scheme != "https") || u.Hostname() == "" {
		return "", errors.New("OTEL_EXPORTER_OTLP_ENDPOINT: want http://host:port or https://host:port")
	}
	return u.JoinPath("v1/metrics").String(), nil
}

type obj = map[string]any

func text(k, v string) obj { return obj{"key": k, "value": obj{"stringValue": v}} }

// reached marks a point with what the check from outside came to.
func reached(point obj, st *stats) obj {
	state := st.port
	if st.cgnat == "yes" && state != portOpen {
		state = "cgnat"
	}
	point["attributes"] = []obj{text("state", state)}
	return point
}

// payload is the ExportMetricsServiceRequest in its JSON form: 64-bit integers go as text.
func payload(st *stats, instance string) []byte {
	now := strconv.FormatInt(st.at.UnixNano(), 10)
	start := strconv.FormatInt(st.started.UnixNano(), 10)
	point := func(n uint64) obj { return obj{"timeUnixNano": now, "asInt": strconv.FormatUint(n, 10)} }
	gauge := func(name, unit string, n uint64) obj {
		return obj{"name": name, "unit": unit, "gauge": obj{"dataPoints": []obj{point(n)}}}
	}
	sum := func(name, unit, attribute string, counts []count) obj {
		points := []obj{}
		for _, c := range counts {
			p := point(c.n)
			p["startTimeUnixNano"] = start
			p["attributes"] = []obj{text(attribute, c.name)}
			points = append(points, p)
		}
		return obj{"name": name, "unit": unit,
			"sum": obj{"aggregationTemporality": 2, "isMonotonic": true, "dataPoints": points}}
	}
	list := []obj{
		gauge("metro.sessions", "", uint64(st.sessions)),
		gauge("metro.rooms", "", uint64(st.rooms)),
		gauge("metro.matches", "", uint64(st.matches)),
		gauge("metro.rooms.limit", "", uint64(st.maxRooms)),
		gauge("metro.mesh.servers", "", uint64(st.meshServers)),
		gauge("metro.mesh.rooms", "", uint64(st.meshRooms)),
		obj{"name": "metro.port", "unit": "", "gauge": obj{"dataPoints": []obj{reached(point(1), st)}}},
		gauge("metro.output.rate", "bit/s", uint64(st.output)),
		gauge("metro.output.limit", "bit/s", uint64(st.maxKbps)*1000),
		sum("metro.packets", "", "direction", []count{{"in", st.packets[0]}, {"out", st.packets[1]}}),
		sum("metro.bytes", "By", "direction", []count{{"in", st.octets[0]}, {"out", st.octets[1]}}),
		sum("metro.dropped", "", "reason", st.drops.counts()),
		sum("metro.refused", "", "reason", refusedCounts(st.refused)),
		gauge("go.memory.used", "By", st.memory),
		gauge("go.goroutine.count", "", uint64(st.goroutines)),
	}
	b, _ := json.Marshal(obj{"resourceMetrics": []obj{{ // strings and numbers only: it cannot fail
		"resource": obj{"attributes": []obj{text("service.name", "metro-server"),
			text("service.version", version), text("service.instance.id", instance)}},
		"scopeMetrics": []obj{{"scope": obj{"name": "metro-server"}, "metrics": list}},
	}}})
	return b
}

// export sends the last snapshot now and then. A failed send is dropped: the next one has the totals.
func export(latest *atomic.Pointer[stats], to string, every, timeout time.Duration, stop <-chan struct{}) {
	client := &http.Client{Timeout: timeout,
		CheckRedirect: func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse }}
	instance, _ := os.Hostname()
	tick := time.NewTicker(every)
	defer tick.Stop()
	failing := false
	for {
		select {
		case <-stop:
			client.CloseIdleConnections()
			return
		case <-tick.C:
		}
		ok := false
		if r, err := client.Post(to, "application/json", bytes.NewReader(payload(latest.Load(), instance))); err == nil {
			io.Copy(io.Discard, io.LimitReader(r.Body, 64<<10))
			r.Body.Close()
			ok = r.StatusCode/100 == 2
		}
		if ok == failing { // it changed; the line never carries the address
			failing = !ok
			if failing {
				log.Print("metrics: the collector is not taking them")
			} else {
				log.Print("metrics: the collector is back")
			}
		}
	}
}
