// SPDX-License-Identifier: GPL-2.0-or-later
package main

import (
	"context"
	"crypto/rand"
	_ "embed"
	"encoding/json"
	"fmt"
	"net"
	"net/http"
	"os/exec"
	"path/filepath"
	"runtime"
	"sort"
	"sync/atomic"
	"time"
)

// Only counters and the last event. No disk logging or timing work per packet.
type monitor struct {
	clients             atomic.Int32
	reads, sent, failed atomic.Uint64
	open, problem       atomic.Value
	discovery           atomic.Bool
	catalog             liveCatalog
}

type state struct {
	Version, Folder     string
	Addresses           []string
	Automatic           bool
	Connections         int32
	Reads, Sent, Failed uint64
	Open, Problem       any
	Library             *summary
}

func addresses(addr *net.TCPAddr) []string {
	if !addr.IP.IsUnspecified() {
		return []string{addr.String()}
	}
	var names []string
	interfaces, _ := net.Interfaces()
	for _, i := range interfaces {
		if i.Flags&net.FlagUp == 0 || i.Flags&net.FlagLoopback != 0 {
			continue
		}
		list, _ := i.Addrs()
		for _, a := range list {
			ip, _, err := net.ParseCIDR(a.String())
			if err == nil && ip.To4() != nil && ip.IsPrivate() {
				names = append(names, fmt.Sprintf("%s:%d", ip, addr.Port))
			}
		}
	}
	sort.Strings(names)
	return names
}

//go:embed dashboard.html
var page []byte

func dashboard(ctx context.Context, folder string, addr *net.TCPAddr, m *monitor) (string, error) {
	listener, err := net.Listen("tcp4", "127.0.0.1:0")
	if err != nil {
		return "", err
	}
	host := listener.Addr().String()
	prefix := "/" + rand.Text() + "/"
	handler := http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if r.Host != host || r.Method != "GET" {
			http.NotFound(w, r)
			return
		}
		w.Header().Set("Cache-Control", "no-store")
		w.Header().Set("Referrer-Policy", "no-referrer")
		w.Header().Set("Content-Security-Policy", "default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; connect-src 'self'; frame-ancestors 'none'; base-uri 'none'")
		switch r.URL.Path {
		case prefix:
			w.Header().Set("Content-Type", "text/html; charset=utf-8")
			w.Write(page)
		case prefix + "status":
			w.Header().Set("Content-Type", "application/json")
			data := state{Version: version, Folder: filepath.Base(folder), Addresses: addresses(addr),
				Automatic:   m.discovery.Load() && addr.Port == portDefault && addr.IP.IsUnspecified(),
				Connections: m.clients.Load(), Reads: m.reads.Load(), Sent: m.sent.Load(), Failed: m.failed.Load(),
				Open: m.open.Load(), Problem: m.problem.Load(), Library: m.catalog.snapshot()}
			json.NewEncoder(w).Encode(data)
		default:
			http.NotFound(w, r)
		}
	})
	s := &http.Server{Handler: handler, ReadHeaderTimeout: 3 * time.Second, WriteTimeout: 4 * time.Second, IdleTimeout: 10 * time.Second, MaxHeaderBytes: 8192}
	stop := context.AfterFunc(ctx, func() { s.Close() })
	go func() { defer stop(); s.Serve(listener) }()
	return "http://" + host + prefix, nil
}
func showBrowser(url string) {
	var cmd *exec.Cmd
	switch runtime.GOOS {
	case "windows":
		cmd = exec.Command("rundll32.exe", "url.dll,FileProtocolHandler", url)
	case "darwin":
		cmd = exec.Command("open", url)
	default:
		cmd = exec.Command("xdg-open", url)
	}
	go cmd.Run()
}
