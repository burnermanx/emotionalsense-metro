// The port of a server that was not given one: drawn once and kept, so that the rule in the router
// and the address the neighbours know stay the same across restarts.
package main

import (
	"log"
	"math/rand/v2"
	"os"
	"path/filepath"
	"strconv"
	"strings"
)

const (
	portMin, portMax = 20000, 60000
	fallbackPort     = 47310
	redraws          = 5 // when the drawn port is taken, here or in the router
)

func portFile() (string, error) {
	dir, err := os.UserConfigDir()
	return filepath.Join(dir, "metro-server", "port"), err
}

func readPort(path string) (uint16, bool) {
	b, err := os.ReadFile(path)
	if err != nil {
		return 0, false
	}
	p, err := strconv.ParseUint(strings.TrimSpace(string(b)), 10, 16)
	return uint16(p), err == nil && p >= 1024
}

func drawPort() uint16 { return portMin + uint16(rand.IntN(portMax-portMin+1)) }

func savePort(path string, port uint16) error {
	if err := os.MkdirAll(filepath.Dir(path), 0o700); err != nil {
		return err
	}
	return os.WriteFile(path, []byte(strconv.Itoa(int(port))+"\n"), 0o600)
}

// keptPort is what "status" looks for: it never draws nor writes.
func keptPort() uint16 {
	if path, err := portFile(); err == nil {
		if p, ok := readPort(path); ok {
			return p
		}
	}
	return fallbackPort
}

// choosePort returns the kept port, or draws and keeps one. drawn says it may be drawn again; with
// nowhere to keep it, it is the fixed one.
func choosePort(path string, pathErr error) (port uint16, drawn bool) {
	err := pathErr
	if err == nil {
		if p, ok := readPort(path); ok {
			return p, true
		}
		port = drawPort()
		if err = savePort(path, port); err == nil {
			return port, true
		}
	}
	log.Printf("cannot keep a drawn port, using %d: %v", fallbackPort, err)
	return fallbackPort, false
}
