package main

import (
	"bytes"
	"errors"
	"io/fs"
	"os"
	"path/filepath"
	"testing"
)

func testLibrary(t *testing.T) (*library, string) {
	t.Helper()
	dir := t.TempDir()
	root, err := os.OpenRoot(dir)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { root.Close() })
	return &library{root: root, pinned: map[string][]os.FileInfo{}}, dir
}

func put(t *testing.T, dir, name string, data []byte) {
	t.Helper()
	p := filepath.Join(dir, filepath.FromSlash(name))
	if err := os.MkdirAll(filepath.Dir(p), 0755); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(p, data, 0644); err != nil {
		t.Fatal(err)
	}
}

func TestSplitChangesAndBounds(t *testing.T) {
	l, dir := testLibrary(t)
	name := "Game One/romfs.bin"
	put(t, dir, name+"/00", []byte("ab"))
	put(t, dir, name+"/02", []byte("ef"))
	if _, err := l.openImage(name); !errors.Is(err, errParts) {
		t.Fatalf("gap: %v", err)
	}
	put(t, dir, name+"/01", []byte("cd"))
	im, err := l.openImage(name)
	if err != nil {
		t.Fatal(err)
	}
	defer im.close()
	out := make([]byte, 4)
	if err = im.read(l, 1, out); err != nil || string(out) != "bcde" {
		t.Fatalf("cross-part read: %s %v", out, err)
	}
	if err = im.read(l, 6, out); !errors.Is(err, fs.ErrInvalid) {
		t.Fatal(err)
	}
	old := filepath.Join(dir, name, "01")
	im.close()
	if err = os.Rename(old, filepath.Join(dir, "previous")); err != nil {
		t.Fatal(err)
	}
	put(t, dir, name+"/01", []byte("XY"))
	if err = im.read(l, 2, out[:2]); !errors.Is(err, errChanged) {
		t.Fatalf("read replaced file: %v", err)
	}
	if _, err = l.openImage(name); !errors.Is(err, errChanged) {
		t.Fatalf("reopened replacement: %v", err)
	}
}

func TestGameFolderAndListing(t *testing.T) {
	l, dir := testLibrary(t)
	const game = "ゲーム 1"
	put(t, dir, game+"/exefs/main", []byte{1})
	put(t, dir, game+"/exefs/main.npdm", []byte{2})
	put(t, dir, game+"/romfs.bin", []byte{3, 4, 5})
	put(t, dir, game+"/private.notes", []byte{6})
	for _, s := range []string{"romfs.bin", "exefs/main", "exefs/main.npdm"} {
		name, err := localName("/" + game + "/" + s)
		if err != nil || l.checkGamePath(name) != nil {
			t.Fatalf("unavailable: %s %v", s, err)
		}
	}
	if err := l.checkGamePath(game + "/private.notes"); !errors.Is(err, fs.ErrNotExist) {
		t.Fatal(err)
	}
	if err := l.checkGamePath("other/info.txt"); err == nil {
		t.Fatal("unprepared folder accepted")
	}
	listing, err := l.listing(game)
	if err != nil || !bytes.Contains(listing, []byte("F 3 romfs.bin\n")) {
		t.Fatalf("%s %v", listing, err)
	}
	im, err := l.openImage(game + "/romfs.bin")
	if err != nil {
		t.Fatal(err)
	}
	defer im.close()
	if err = os.Truncate(filepath.Join(dir, game, "romfs.bin"), 1); err != nil {
		t.Fatal(err)
	}
	if err = im.read(l, 0, make([]byte, 3)); err == nil {
		t.Fatal("truncated read succeeded")
	}
}

func TestFolderScope(t *testing.T) {
	l, dir := testLibrary(t)
	outside := t.TempDir()
	put(t, outside, "exefs/main", []byte("outside"))
	if err := os.Symlink(outside, filepath.Join(dir, "external")); err != nil {
		t.Skip(err)
	}
	if _, err := l.openImage(filepath.Join("external", "exefs", "main")); err == nil {
		t.Fatal("file outside share opened")
	}
}

func TestGameArchives(t *testing.T) {
	l, dir := testLibrary(t)
	for _, name := range []string{"Game.NUP", "Games/Game.nup.001", "Game.nup.00", "Games/Title.NSP", "Card.xci", "Games/Title.nsp.001", "Card.XCI.02"} {
		if err := l.checkGamePath(name); err != nil {
			t.Fatal(name, err)
		}
		put(t, dir, name, []byte("demo"))
		im, err := l.openImage(name)
		if err != nil {
			t.Fatal(err)
		}
		im.close()
		put(t, dir, name, []byte("different"))
		if _, err = l.openImage(name); !errors.Is(err, errChanged) {
			t.Fatalf("unnoticed change to %q", name)
		}
	}
	for _, name := range []string{"note.nup.bak", "Game.nup.1x", "game.nup.0000", "private.txt", "game.nup.", "Game.xci.bak", "Game.nsp.txt", "Game.nsz"} {
		if l.checkGamePath(name) == nil {
			t.Fatal(name)
		}
	}
}
