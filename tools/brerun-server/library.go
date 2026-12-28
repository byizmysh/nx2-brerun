// SPDX-License-Identifier: GPL-2.0-or-later
package main

import (
	"bytes"
	"errors"
	"fmt"
	"io"
	"io/fs"
	"math"
	"os"
	"path"
	"path/filepath"
	"sort"
	"strings"
	"sync"
	"unicode/utf8"
)

var (
	errParts   = errors.New("RomFS parts must be consecutive nonempty files numbered 00 through 63")
	errChanged = errors.New("shared image changed; restart BreRun PC Link after finishing the current game")
	errLimit   = errors.New("library limit exceeded")
)

type library struct {
	meter *monitor
	root  *os.Root
	mu    sync.Mutex
	// Keep the identity of streamed images across console reconnects. Only
	// metadata is retained. The next server session accepts library updates.
	pinned map[string][]os.FileInfo
}

func componentOK(s string) bool {
	return s != "" && len(s) <= 255 && utf8.ValidString(s) && !strings.HasPrefix(s, ".") &&
		!strings.HasSuffix(s, ".") && !strings.HasSuffix(s, " ") &&
		!strings.ContainsAny(s, "/\\:*?\"<>|") &&
		strings.IndexFunc(s, func(r rune) bool { return r < 32 || r == 127 }) == -1
}

func localName(wire string) (string, error) {
	if wire == "/" {
		return ".", nil
	}
	if len(wire) > 0x300 || !strings.HasPrefix(wire, "/") {
		return "", fs.ErrInvalid
	}
	for _, part := range strings.Split(wire[1:], "/") {
		if !componentOK(part) {
			return "", fs.ErrInvalid
		}
	}
	return filepath.Localize(wire[1:])
}

type part struct {
	name string
	info os.FileInfo
}

type imageFile struct {
	parts     []part
	size      int64
	openIndex int
	file      *os.File
}

func (im *imageFile) close() {
	if im.file != nil {
		im.file.Close()
		im.file = nil
	}
}

func fileMatches(a, b os.FileInfo) bool {
	return a.Mode().IsRegular() && b.Mode().IsRegular() &&
		os.SameFile(a, b) && a.Size() == b.Size() && a.ModTime().Equal(b.ModTime())
}

// Read only enough entries to decide whether the split image is usable.
func (l *library) describe(name string) (*imageFile, error) {
	st, err := l.root.Lstat(name)
	if errors.Is(err, fs.ErrNotExist) && archiveType(name) != "" {
		idx, e := l.index(filepath.Dir(name))
		if e != nil {
			return nil, e
		}
		if im := idx.virtual[filepath.Base(name)]; im != nil {
			return im, nil
		}
	}
	if err != nil {
		return nil, err
	}
	im := &imageFile{openIndex: -1}
	if st.Mode().IsRegular() {
		im.parts = []part{{name, st}}
		im.size = st.Size()
		return im, nil
	}
	if !st.IsDir() || filepath.Base(name) != "romfs.bin" {
		return nil, fs.ErrNotExist
	}
	dir, err := l.root.Open(name)
	if err != nil {
		return nil, err
	}
	defer dir.Close()
	list, err := dir.ReadDir(132)
	if err != nil && !errors.Is(err, io.EOF) {
		return nil, err
	}
	// Finder and Explorer can add their own metadata to a split image.
	if len(list) >= 132 {
		return nil, errParts
	}
	visible := list[:0]
	for _, f := range list {
		if f.Name() == ".DS_Store" || strings.HasPrefix(f.Name(), "._") || f.Name() == "desktop.ini" || f.Name() == "Thumbs.db" {
			continue
		}
		visible = append(visible, f)
	}
	list = visible
	if len(list) == 0 || len(list) > 64 {
		return nil, errParts
	}
	sort.Slice(list, func(i, j int) bool { return list[i].Name() < list[j].Name() })
	for i, e := range list {
		if e.Name() != fmt.Sprintf("%02d", i) {
			return nil, errParts
		}
		p := filepath.Join(name, e.Name())
		info, err := l.root.Lstat(p)
		if err != nil {
			return nil, err
		}
		if !info.Mode().IsRegular() || info.Size() <= 0 || info.Size() > math.MaxInt64-im.size {
			return nil, errParts
		}
		im.parts = append(im.parts, part{p, info})
		im.size += info.Size()
	}
	return im, nil
}

func (l *library) openImage(name string) (*imageFile, error) {
	im, err := l.describe(name)
	if err != nil {
		return nil, err
	}
	if filepath.Base(name) != "romfs.bin" && !gameArchive(filepath.Base(name)) {
		return im, nil
	}
	l.mu.Lock()
	defer l.mu.Unlock()
	if prev, ok := l.pinned[name]; ok {
		if len(prev) != len(im.parts) {
			return nil, errChanged
		}
		for i, p := range im.parts {
			if !fileMatches(prev[i], p.info) {
				return nil, errChanged
			}
		}
	} else {
		if len(l.pinned) >= 2048 {
			return nil, errLimit
		}
		infos := make([]os.FileInfo, len(im.parts))
		for i, p := range im.parts {
			infos[i] = p.info
		}
		l.pinned[name] = infos
	}
	return im, nil
}

func (im *imageFile) read(l *library, offset uint64, out []byte) error {
	if offset > uint64(im.size) || uint64(len(out)) > uint64(im.size)-offset {
		return fs.ErrInvalid
	}
	for i, p := range im.parts {
		if len(out) == 0 {
			return nil
		}
		size := uint64(p.info.Size())
		if offset >= size {
			offset -= size
			continue
		}
		info, err := l.root.Lstat(p.name)
		if err != nil {
			return err
		}
		if !fileMatches(info, p.info) {
			return errChanged
		}
		if im.file == nil || im.openIndex != i {
			im.close()
			f, err := l.root.OpenFile(p.name, os.O_RDONLY|regularOpenFlags, 0)
			if err != nil {
				return err
			}
			im.file = f
			im.openIndex = i
		}
		n := min(uint64(len(out)), size-offset)
		if _, err := im.file.ReadAt(out[:n], int64(offset)); err != nil {
			return err
		}
		info, err = im.file.Stat()
		if err != nil {
			return err
		}
		if !fileMatches(info, p.info) {
			return errChanged
		}
		out = out[n:]
		offset = 0
	}
	if len(out) != 0 {
		return io.ErrUnexpectedEOF
	}
	return nil
}

// LIST must describe unsupported layouts too, so BreRun can explain or skip
// them. Expose a malformed romfs.bin directory as a directory, never as a
// successful partial image.
func (l *library) listing(name string) ([]byte, error) {
	idx, err := l.index(name)
	if err != nil {
		return nil, err
	}
	var out bytes.Buffer
	names := make([]string, 0, len(idx.virtual))
	for name := range idx.virtual {
		names = append(names, name)
	}
	sort.Strings(names)
	for _, leaf := range names {
		im := idx.virtual[leaf]
		fmt.Fprintf(&out, "F %d %s\n", im.size, leaf)
		if out.Len() > 4<<20 {
			return nil, errLimit
		}
	}
	for _, info := range idx.entries {
		e := info
		p := filepath.Join(name, e.Name())
		if info.IsDir() && e.Name() == "romfs.bin" {
			im, err := l.describe(p)
			idx.splitRomChecked, idx.splitRomOK = true, err == nil && im.size > 0
			switch {
			case err == nil:
				fmt.Fprintf(&out, "F %d %s\n", im.size, e.Name())
			case errors.Is(err, errParts):
				fmt.Fprintf(&out, "D %s\n", e.Name())
			default:
				return nil, err
			}
		} else if info.IsDir() {
			fmt.Fprintf(&out, "D %s\n", e.Name())
		} else if info.Mode().IsRegular() {
			fmt.Fprintf(&out, "F %d %s\n", info.Size(), e.Name())
		}
		if out.Len() > 4<<20 {
			return nil, errLimit
		}
	}
	if l.meter != nil && filepath.Base(name) != "exefs" && filepath.Base(name) != "romfs.bin" {
		l.meter.catalog.put(name, l.describeFolder(name, idx), false)
	}
	return out.Bytes(), nil
}

// Recognize plain images and the numbered inputs used by the virtual reader.
func gameArchive(leaf string) bool {
	name := strings.ToLower(leaf)
	if dot := strings.LastIndexByte(name, '.'); dot > 0 {
		part := name[dot+1:]
		if len(part) >= 1 && len(part) <= 3 && strings.Trim(part, "0123456789") == "" {
			name = name[:dot]
		}
	}
	return len(name) > 4 && (strings.HasSuffix(name, ".nup") || strings.HasSuffix(name, ".nsp") || strings.HasSuffix(name, ".xci"))
}

// OPEN serves the game formats consumed by BreRun. Other files (including
// unrelated files in the chosen library) cannot be downloaded by name.
func (l *library) checkGamePath(name string) error {
	slash := filepath.ToSlash(name)
	dir, leaf := path.Split(slash)
	game := path.Clean(dir)
	if gameArchive(leaf) {
		return nil
	}
	switch leaf {
	case "romfs.bin", "info.txt", "direct.txt", "control.nacp", "icon.jpg", "icon.png":
	default:
		if path.Base(game) != "exefs" {
			return fs.ErrNotExist
		}
		game = path.Dir(game)
		if leaf != "main" && leaf != "main.npdm" && leaf != "rtld" && leaf != "sdk" &&
			!(len(leaf) == 7 && strings.HasPrefix(leaf, "subsdk") && leaf[6] >= '0' && leaf[6] <= '9') {
			return fs.ErrNotExist
		}
	}
	for _, marker := range []string{"exefs/main", "exefs/main.npdm"} {
		info, err := l.root.Lstat(filepath.FromSlash(path.Join(game, marker)))
		if err != nil {
			return err
		}
		if !info.Mode().IsRegular() {
			return fs.ErrNotExist
		}
	}
	return nil
}
