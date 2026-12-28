// SPDX-License-Identifier: GPL-2.0-or-later
package main

import (
	"bytes"
	"context"
	"errors"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"testing"
)

func TestVirtualArchives(t *testing.T) {
	l, dir := testLibrary(t)
	for _, name := range []string{"星の旅.NSP", "cart.xci", "Set.NUP"} {
		for suffix, data := range map[string]string{".001": "abcd", ".002": "ef", ".003": "ghij"} {
			put(t, dir, name+suffix, []byte(data))
		}
		wire, err := l.listing(".")
		if err != nil || !strings.Contains(string(wire), "F 10 "+name+"\n") || strings.Contains(string(wire), name+".00") {
			t.Fatal(string(wire), err)
		}
		im, err := l.openImage(name)
		if err != nil {
			t.Fatal(err)
		}
		defer im.close()
		b := make([]byte, 6)
		if err = im.read(l, 2, b); err != nil || string(b) != "cdefgh" {
			t.Fatal(string(b), err)
		}
		put(t, dir, name+".002", []byte("changed"))
		if err = im.read(l, 1, b); !errors.Is(err, errChanged) {
			t.Fatal("replacement", err)
		}
		if _, err = l.openImage(name); !errors.Is(err, errChanged) {
			t.Fatal("reconnect", err)
		}
	}
}
func TestInventory(t *testing.T) {
	l, dir := testLibrary(t)
	for _, p := range []string{"game.nup.001", "game.nup.002", "a.nsp.00", "a.nsp.01", "b.xci.01", "b.xci.03", "c.nsp.00", "c.nsp.001", "d.xci", "d.xci.00", "d.xci.01", "a.nsz", "old/exefs/main", "old/exefs/main.npdm", "old/romfs.bin/00", "old/romfs.bin/.DS_Store", "old/romfs.bin/._00", "$RECYCLE.BIN/hidden.xci"} {
		put(t, dir, filepath.FromSlash(p), []byte("test"))
	}
	got := inventory(context.Background(), dir)
	if got.NUP != 1 || got.NSP != 1 || got.XCI != 1 || got.Prepared != 1 || got.Split != 2 || got.Skipped != 4 {
		t.Fatalf("%+v", got)
	}
	listing, e := l.listing(".")
	if e != nil || bytes.Contains(listing, []byte("b.xci")) || bytes.Contains(listing, []byte("c.nsp")) || !bytes.Contains(listing, []byte("F 4 d.xci\n")) {
		t.Fatal(string(listing), e)
	}
}

func TestOneWireNamePerSet(t *testing.T) {
	l, dir := testLibrary(t)
	for _, file := range []string{"single.nup", "single.nup.00", "single.nup.01", "Zero.NUP.00", "Zero.NUP.01",
		"one.nup.001", "one.nup.002", "gap.nup.01", "gap.nup.03", "mix.nup.00", "mix.nup.001",
		"empty.nsp", "empty.xci", "empty.nup", "partial.nup.001", "partial.nup.002"} {
		data := []byte("abc")
		if strings.HasPrefix(file, "empty.") || file == "partial.nup.002" {
			data = nil
		}
		put(t, dir, file, data)
	}
	wire, err := l.listing(".")
	if err != nil {
		t.Fatal(err)
	}
	if strings.Count(string(wire), "\n") != 3 ||
		!strings.Contains(string(wire), "F 6 Zero.NUP\n") ||
		!strings.Contains(string(wire), "F 6 one.nup\n") ||
		!strings.Contains(string(wire), "F 3 single.nup\n") {
		t.Fatalf("unexpected console entries:\n%s", wire)
	}
	s := inventory(context.Background(), dir)
	if s.NUP != 3 || s.NSP+s.XCI != 0 || s.Split != 2 || s.Skipped != 7 {
		t.Fatalf("%+v", s)
	}
	im, err := l.openImage("Zero.NUP")
	if err != nil {
		t.Fatal(err)
	}
	defer im.close()
	b := make([]byte, 4)
	if err = im.read(l, 1, b); err != nil || string(b) != "bcab" {
		t.Fatal(string(b), err)
	}
}

func TestPartWidthAndDuplicateSets(t *testing.T) {
	l, dir := testLibrary(t)
	for _, name := range []string{"case.nup.00", "case.nup.01", "CASE.nup.01", "CASE.nup.02", "w.nup.9", "w.nup.10", "game.xci.01", "game.xci.02"} {
		put(t, dir, name, []byte("ok"))
	}
	if _, e := l.root.Lstat("CASE.nup.00"); e == nil {
		t.Skip("case-insensitive volume")
	}
	got, err := l.listing(".")
	if err != nil || string(got) != "F 4 game.xci\n" {
		t.Fatalf("ambiguous library: %s %v", got, err)
	}
}

func TestRefreshWithoutPolling(t *testing.T) {
	l, dir := testLibrary(t)
	m := &monitor{}
	l.meter = m
	put(t, dir, "Console/day.nsp", []byte("data"))
	put(t, dir, "ignored.nsz", []byte("data"))
	first := m.scan(context.Background(), dir)
	if first.NSP != 1 || first.Skipped != 1 {
		t.Fatal(first)
	}
	put(t, dir, "Console/late.nup.00", []byte("ab"))
	put(t, dir, "Console/late.nup.01", []byte("cd"))
	if got := m.catalog.snapshot(); got.NUP != 0 {
		t.Fatal("polled instead of waiting for a folder list")
	}
	if _, err := l.listing("Console"); err != nil {
		t.Fatal(err)
	}
	got := m.catalog.snapshot()
	if got.NUP != 1 || got.NSP != 1 || got.Split != 1 || got.Skipped != 1 {
		t.Fatal(got)
	}
	if err := os.RemoveAll(filepath.Join(dir, "Console")); err != nil {
		t.Fatal(err)
	}
	if err := os.Remove(filepath.Join(dir, "ignored.nsz")); err != nil {
		t.Fatal(err)
	}
	if _, err := l.listing("."); err != nil {
		t.Fatal(err)
	}
	after := m.catalog.snapshot()
	if after.NUP+after.NSP+after.Split+after.Skipped != 0 || len(after.Issues) > 0 {
		t.Fatal(after)
	}
	if got.NUP != 1 || got.Skipped != 1 {
		t.Fatal("published snapshot mutated")
	}
}

func TestLiveCatalogPrecedenceAndFailure(t *testing.T) {
	l, dir := testLibrary(t)
	m := &monitor{}
	l.meter = m
	put(t, dir, "games/One.nsp", []byte("a"))
	if _, err := l.listing("."); err != nil {
		t.Fatal(err)
	}
	if _, err := l.listing("games"); err != nil {
		t.Fatal(err)
	}
	// A slow initial scan must not overwrite new counts.
	m.catalog.put("games", &folderView{}, true)
	m.catalog.finish()
	first := m.catalog.snapshot()
	if first.NSP != 1 || !first.Scanned {
		t.Fatal(first)
	}
	if err := os.Rename(filepath.Join(dir, "games"), filepath.Join(dir, "old")); err != nil {
		t.Fatal(err)
	}
	if _, err := l.listing("games"); err == nil {
		t.Fatal("expected a failed listing")
	}
	if m.catalog.snapshot() != first {
		t.Fatal("discarded previously readable folder")
	}
	if _, err := l.listing("."); err != nil {
		t.Fatal(err)
	}
	if m.catalog.snapshot().Scanned {
		t.Fatal("waiting for renamed folder")
	}
	if _, err := l.listing("old"); err != nil {
		t.Fatal(err)
	}
	if s := m.catalog.snapshot(); s.NSP != 1 || !s.Scanned {
		t.Fatal(s)
	}
}

func TestSimultaneousRefresh(t *testing.T) {
	l, dir := testLibrary(t)
	m := &monitor{}
	l.meter = m
	put(t, dir, "Library/One.nsp", []byte("data"))
	m.scan(context.Background(), dir)
	var g sync.WaitGroup
	for i := 0; i < 4; i++ {
		g.Add(1)
		go func() {
			defer g.Done()
			for n := 0; n < 50; n++ {
				if _, err := l.listing("Library"); err != nil {
					t.Error(err)
					return
				}
				if got := m.catalog.snapshot(); got.NSP != 1 {
					t.Error(got)
					return
				}
			}
		}()
	}
	g.Wait()
}
