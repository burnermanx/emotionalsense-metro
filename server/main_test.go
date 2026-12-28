package main

import (
	"reflect"
	"testing"
)

func TestConfig(t *testing.T) {
	env := map[string]string{}
	get := func(k string) string { return env[k] }
	if c, err := loadConfig(get); err != nil || !reflect.DeepEqual(c, config{listen: ":47310", maxRooms: 100, maxKbps: 16000}) {
		t.Fatal(c, err)
	}
	for k, bad := range map[string][]string{"METRO_MAX_ROOMS": {"0", "501", "x"}, "METRO_MAX_KBPS": {"0", "-1", "1.5"}} {
		for _, v := range bad {
			env = map[string]string{k: v}
			if _, err := loadConfig(get); err == nil {
				t.Errorf("%s=%s accepted", k, v)
			}
		}
	}
	env = map[string]string{"OTEL_EXPORTER_OTLP_ENDPOINT": "collector:4318"}
	if _, err := loadConfig(get); err == nil {
		t.Error("an endpoint without a scheme accepted")
	}
	if _, err := listen("nonsense"); err == nil {
		t.Error("bad METRO_LISTEN accepted")
	}
}
