// SPDX-License-Identifier: GPL-2.0-or-later
package main

import (
	"context"
	"encoding/json"
	"fmt"
	"net"
	"net/http"
	"path/filepath"
	"strconv"
	"testing"
	"time"
)

func TestRememberFolder(t *testing.T) {
	home := t.TempDir()
	t.Setenv("XDG_CONFIG_HOME", home)
	t.Setenv("HOME", home)
	t.Setenv("AppData", home)
	dir := t.TempDir()
	if folderPreference(dir, true) != dir || folderPreference("", false) != dir {
		t.Fatal("could not remember folder")
	}
	if folderPreference(filepath.Join(dir, "gone"), true) == "" || folderPreference("", false) != "" {
		t.Fatal("remembered missing path")
	}
}

func TestManualWhenUDPBusy(t *testing.T) {
	loop := net.IPv4(127, 0, 0, 1)
	blocker, e := net.ListenUDP("udp4", &net.UDPAddr{IP: loop})
	if e != nil {
		t.Fatal(e)
	}
	defer blocker.Close()
	port := blocker.LocalAddr().(*net.UDPAddr).Port
	dir := t.TempDir()
	ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
	defer cancel()
	done := make(chan error, 1)
	ready := make(chan *net.TCPAddr, 1)
	m := &monitor{}
	go func() {
		done <- serveLibrary(ctx, dir, "127.0.0.1", port, m, func(addr *net.TCPAddr) { ready <- addr })
	}()
	select {
	case <-ready:
	case err := <-done:
		t.Fatal(err)
	case <-ctx.Done():
		t.Fatal("timed out")
	}
	if m.discovery.Load() {
		t.Fatal("UDP still marked available")
	}
	c, err := net.DialTimeout("tcp4", "127.0.0.1:"+strconv.Itoa(port), time.Second)
	if err != nil {
		t.Fatal(err)
	}
	defer c.Close()
	cancel()
	if e = <-done; e != nil {
		t.Fatal(e)
	}
}

func TestDashboard(t *testing.T) {
	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	m := &monitor{}
	m.catalog.put(".", &folderView{summary: summary{NSP: 3}}, true)
	m.catalog.finish()
	m.clients.Add(1)
	m.sent.Add(1 << 33)
	m.open.Store("Demo game.nsp")
	url, e := dashboard(ctx, t.TempDir(), &net.TCPAddr{IP: net.IPv4(192, 168, 10, 8), Port: 28380}, m)
	if e != nil {
		t.Fatal(e)
	}
	client := http.Client{Timeout: 2 * time.Second, Transport: &http.Transport{Proxy: nil}}
	defer client.CloseIdleConnections()
	for _, item := range []struct {
		method, host, path string
		expected           int
	}{
		{"GET", "", "", 200}, {"GET", "", "status", 200}, {"POST", "", "status", 404}, {"GET", "example.invalid", "status", 404}, {"GET", "", "unknown", 404}} {
		req, _ := http.NewRequest(item.method, url+item.path, nil)
		if item.host != "" {
			req.Host = item.host
		}
		res, e := client.Do(req)
		if e != nil {
			t.Fatal(e)
		}
		if res.StatusCode != item.expected {
			t.Fatal(fmt.Sprint(item, res.StatusCode))
		}
		if item.path == "status" && res.StatusCode == 200 {
			var data state
			if json.NewDecoder(res.Body).Decode(&data) != nil || data.Connections != 1 || data.Sent != 1<<33 || data.Open != "Demo game.nsp" || data.Library.NSP != 3 {
				t.Fatal(data)
			}
		}
		res.Body.Close()
	}
}
