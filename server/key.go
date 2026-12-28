// The server's key: drawn once and kept beside the port, because the list approves it.
package main

import (
	"crypto/ed25519"
	"crypto/rand"
	"encoding/hex"
	"errors"
	"fmt"
	"io/fs"
	"log"
	"os"
	"path/filepath"
	"strings"
)

func keyFile() (string, error) {
	port, err := portFile()
	return filepath.Join(filepath.Dir(port), "key"), err
}

// loadKey returns the kept key, or draws and keeps one. A damaged or unreadable file is an error and
// is never written over. kept false: there is nowhere to keep it, so it cannot be approved.
func loadKey(path string, pathErr error) (priv ed25519.PrivateKey, kept bool, err error) {
	err = pathErr
	if err == nil {
		var b []byte
		if b, err = os.ReadFile(path); err == nil {
			seed, e := hex.DecodeString(strings.TrimSpace(string(b)))
			if e != nil || len(seed) != ed25519.SeedSize {
				return nil, false, fmt.Errorf("%s is damaged: restore it, or delete it to draw a new key, which has to be approved again", path)
			}
			return ed25519.NewKeyFromSeed(seed), true, nil
		}
		if !errors.Is(err, fs.ErrNotExist) {
			return nil, false, fmt.Errorf("reading the key: %w; make it readable to the server", err)
		}
	}
	_, priv, err = ed25519.GenerateKey(rand.Reader)
	if err != nil {
		return nil, false, err
	}
	if err = pathErr; err == nil {
		err = saveKey(path, priv.Seed())
	}
	if err != nil {
		log.Printf("cannot keep a key, so this one is in memory only and cannot be approved: %v", err)
		return priv, false, nil
	}
	return priv, true, nil
}

// saveKey writes beside the file and renames, so that no half-written key is ever read.
func saveKey(path string, seed []byte) error {
	dir := filepath.Dir(path)
	if err := os.MkdirAll(dir, 0o700); err != nil {
		return err
	}
	f, err := os.CreateTemp(dir, "key-*") // 0600
	if err != nil {
		return err
	}
	defer os.Remove(f.Name())
	_, err = fmt.Fprintf(f, "%x\n", seed)
	if err == nil {
		err = f.Sync()
	}
	if e := f.Close(); err == nil {
		err = e
	}
	if err == nil {
		err = os.Rename(f.Name(), path)
	}
	return err
}
