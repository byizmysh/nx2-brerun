// SPDX-License-Identifier: GPL-2.0-or-later
package main

import (
	"context"
	"errors"
	"fmt"
	"io"
	"io/fs"
	"math"
	"os"
	"path/filepath"
	"sort"
	"strconv"
	"strings"
	"sync"
)

// Use the same wire names for a whole file and an unambiguous sequence of
// numbered parts. In particular, both .00 and .01 can be start names on
// the console. Advertising the unified name prevents duplicate NUP cards.
func numbered(leaf string) (string, int, int) {
	i := strings.LastIndexByte(leaf, '.')
	if i < 5 || !gameArchive(leaf) {
		return "", 0, 0
	}
	n, err := strconv.Atoi(leaf[i+1:])
	if err != nil {
		return "", 0, 0
	}
	return leaf[:i], n, len(leaf) - i - 1
}

func joinParts(parts []part) (*imageFile, error) {
	if len(parts) < 2 || len(parts) > 100 {
		return nil, errParts
	}
	sort.Slice(parts, func(i, j int) bool {
		_, a, _ := numbered(parts[i].name)
		_, b, _ := numbered(parts[j].name)
		return a < b
	})
	base, first, width := numbered(parts[0].name)
	if first > 1 || base == "" || (width == 1 && first+len(parts) > 10) || (width == 2 && first+len(parts) > 100) {
		return nil, errParts
	}
	im := &imageFile{openIndex: -1, parts: parts}
	for i, p := range parts {
		if p.name != fmt.Sprintf("%s.%0*d", base, width, first+i) || p.info.Size() <= 0 || p.info.Size() > math.MaxInt64-im.size {
			return nil, errParts
		}
		im.size += p.info.Size()
	}
	return im, nil
}

func archiveType(s string) string {
	switch strings.ToLower(filepath.Ext(s)) {
	case ".xci", ".nsp", ".nup":
		return strings.ToLower(filepath.Ext(s))
	}
	return ""
}

type folderIndex struct {
	// Set only on this listing. Share the split layout check between the
	// console response and the dashboard without caching across requests.
	splitRomChecked, splitRomOK bool
	entries                     []os.FileInfo
	virtual                     map[string]*imageFile
	issues                      []string
}

func (l *library) index(name string) (*folderIndex, error) {
	d, err := l.root.OpenFile(name, os.O_RDONLY|regularOpenFlags, 0)
	if err != nil {
		return nil, err
	}
	defer d.Close()
	idx := &folderIndex{virtual: make(map[string]*imageFile)}
	groups := map[string][]part{}
	variants := map[string]int{}
	taken := map[string]bool{}
	seen := 0
	for {
		batch, readErr := d.ReadDir(128)
		if readErr != nil && !errors.Is(readErr, io.EOF) {
			return nil, readErr
		}
		for _, e := range batch {
			seen++
			if seen > 100000 {
				return nil, errLimit
			}
			leaf := e.Name()
			if !componentOK(leaf) || e.Type()&os.ModeSymlink != 0 || strings.EqualFold(leaf, "System Volume Information") || strings.EqualFold(leaf, "$Recycle.Bin") || strings.EqualFold(leaf, "RECYCLER") {
				continue
			}
			p := filepath.Join(name, leaf)
			if len(filepath.ToSlash(p)) >= 0x300 || strings.ContainsAny(leaf, "#;=") {
				if e.IsDir() || gameArchive(leaf) {
					idx.issues = append(idx.issues, leaf+" · Shorten this path or remove # ; =")
				}
				continue
			}
			info, err := l.root.Lstat(p)
			if errors.Is(err, fs.ErrNotExist) {
				continue
			}
			if err != nil {
				return nil, err
			}
			if info.IsDir() || info.Mode().IsRegular() {
				taken[strings.ToLower(leaf)] = true
			}
			if info.Mode().IsRegular() {
				if base, _, _ := numbered(leaf); base != "" {
					if len(groups[base]) == 0 {
						variants[strings.ToLower(base)]++
					}
					groups[base] = append(groups[base], part{p, info})
					continue
				}
				if archiveType(leaf) != "" && info.Size() == 0 {
					idx.issues = append(idx.issues, leaf+" · Empty file")
					continue
				}
			}
			idx.entries = append(idx.entries, info)
		}
		if errors.Is(readErr, io.EOF) {
			break
		}
	}
	for base, parts := range groups {
		if variants[strings.ToLower(base)] > 1 {
			idx.issues = append(idx.issues, base+" · Ambiguous names differ only in letter case")
			continue
		}
		if taken[strings.ToLower(base)] {
			idx.issues = append(idx.issues, base+" · Whole name already exists, skipped numbered parts")
			continue
		}
		im, err := joinParts(parts)
		if err != nil {
			idx.issues = append(idx.issues, base+" · Check for empty, missing or mixed parts")
			continue
		}
		idx.virtual[base] = im
	}
	return idx, nil
}

type summary struct {
	NUP, NSP, XCI, Prepared, Split, Skipped int
	Issues                                  []string
	Scanned                                 bool
}

func (s *summary) warn(msg string) {
	s.Skipped++
	if len(s.Issues) < 8 {
		s.Issues = append(s.Issues, msg)
	}
}
func (s *summary) count(leaf string) {
	switch archiveType(leaf) {
	case ".nup":
		s.NUP++
	case ".nsp":
		s.NSP++
	case ".xci":
		s.XCI++
	}
}

// Keep only counts and child folder names. Never retain images or open files
// on behalf of the dashboard. A normal LIST replaces one folder at a time.
type folderView struct {
	summary
	children []string
	entries  int
}
type liveCatalog struct {
	mu     sync.Mutex
	nodes  map[string]*folderView
	cached *summary
	ready  bool
}

func (l *library) describeFolder(name string, idx *folderIndex) *folderView {
	v := &folderView{entries: len(idx.entries) + len(idx.virtual)}
	sort.Strings(idx.issues)
	for _, msg := range idx.issues {
		v.warn(filepath.Join(name, msg))
	}
	for base := range idx.virtual {
		v.count(base)
		v.Split++
	}
	code, rom, imageOK := false, false, false
	for _, f := range idx.entries {
		leaf := f.Name()
		if leaf == "romfs.bin" {
			rom = true
			if f.IsDir() {
				if idx.splitRomChecked {
					imageOK = idx.splitRomOK
				} else {
					im, err := l.describe(filepath.Join(name, leaf))
					imageOK = err == nil && im.size > 0
				}
			} else {
				imageOK = f.Mode().IsRegular() && f.Size() > 0
			}
			continue
		}
		if f.IsDir() {
			if leaf == "exefs" {
				code = true
			} else if len(v.children) < 2048 {
				v.children = append(v.children, filepath.Join(name, leaf))
			}
		} else if f.Mode().IsRegular() {
			if strings.EqualFold(filepath.Ext(leaf), ".nsz") {
				v.warn(filepath.Join(name, leaf) + " · Convert to NSP on microSD first")
			} else {
				v.count(leaf)
			}
		}
	}
	if rom && code {
		v.children = nil
		ok := imageOK
		for _, file := range []string{"exefs/main", "exefs/main.npdm"} {
			im, err := l.describe(filepath.Join(name, file))
			if err != nil || im.size == 0 {
				ok = false
				break
			}
		}
		if ok {
			v.Prepared++
		} else {
			v.warn(name + " · Check exefs and romfs.bin")
		}
	} else if code || rom {
		v.warn(name + " · Check exefs and romfs.bin")
	}
	sort.Strings(v.children)
	return v
}

func (c *liveCatalog) put(name string, v *folderView, initial bool) {
	c.mu.Lock()
	defer c.mu.Unlock()
	if c.nodes == nil {
		c.nodes = make(map[string]*folderView)
	}
	if old := c.nodes[name]; old != nil {
		// A live console refresh wins a race with the startup scan.
		if initial {
			return
		}
		for _, child := range old.children {
			i := sort.SearchStrings(v.children, child)
			if i == len(v.children) || v.children[i] != child {
				c.forget(child)
			}
		}
	} else if len(c.nodes) >= 2048 {
		return
	}
	c.nodes[name] = v
	c.cached = nil
}

func (c *liveCatalog) forget(name string) {
	if old := c.nodes[name]; old != nil {
		delete(c.nodes, name)
		for _, child := range old.children {
			c.forget(child)
		}
	}
}

func walkViews(ctx context.Context, lookup func(string) *folderView) summary {
	result := summary{Scanned: true}
	type dir struct {
		name  string
		depth int
	}
	queue := []dir{{".", 0}}
	entries := 0
	for i := 0; i < len(queue); i++ {
		if ctx.Err() != nil {
			result.Scanned = false
			break
		}
		item := queue[i]
		v := lookup(item.name)
		if v == nil {
			result.Scanned = false
			continue
		}
		entries += v.entries
		if entries > 100000 {
			result.warn("Library entry limit reached")
			break
		}
		result.NUP += v.NUP
		result.NSP += v.NSP
		result.XCI += v.XCI
		result.Prepared += v.Prepared
		result.Split += v.Split
		result.Skipped += v.Skipped
		result.Issues = append(result.Issues, v.Issues[:min(8-len(result.Issues), len(v.Issues))]...)
		for _, sub := range v.children {
			if item.depth >= 4 || len(queue) >= 2048 {
				result.warn(item.name + " · Move games closer to the shared folder")
				break
			}
			queue = append(queue, dir{sub, item.depth + 1})
		}
	}
	return result
}

func (c *liveCatalog) snapshot() *summary {
	c.mu.Lock()
	defer c.mu.Unlock()
	if !c.ready {
		return nil
	}
	if c.cached == nil {
		data := walkViews(context.Background(), func(name string) *folderView { return c.nodes[name] })
		c.cached = &data
	}
	return c.cached
}

func inventory(ctx context.Context, folder string) summary {
	return (*monitor)(nil).scan(ctx, folder)
}
func (m *monitor) scan(ctx context.Context, folder string) summary {
	root, err := os.OpenRoot(folder)
	if err != nil {
		result := summary{}
		result.warn("Cannot open the selected folder")
		if m != nil {
			m.catalog.put(".", &folderView{summary: result}, true)
			m.catalog.finish()
		}
		return result
	}
	defer root.Close()
	l := library{root: root}
	result := walkViews(ctx, func(name string) *folderView {
		idx, err := l.index(name)
		v := &folderView{}
		if err != nil {
			v.warn(name + " · Cannot list this folder")
		} else {
			v = l.describeFolder(name, idx)
		}
		if m != nil {
			m.catalog.put(name, v, true)
		}
		return v
	})
	if m != nil {
		m.catalog.finish()
	}
	return result
}
func (c *liveCatalog) finish() { c.mu.Lock(); c.ready = true; c.mu.Unlock() }
