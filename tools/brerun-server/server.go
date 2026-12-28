// SPDX-License-Identifier: GPL-2.0-or-later
package main

import (
	"context"
	"encoding/binary"
	"errors"
	"fmt"
	"io"
	"io/fs"
	"log"
	"net"
	"os"
	"strconv"
	"sync"
	"time"
)

const (
	portDefault = 28380
	openRequest = 1
	readRequest = 2
	listRequest = 3
	maxRead     = 1 << 20
)

func localPeer(ip net.IP) bool { return ip.To4() != nil && (ip.IsPrivate() || ip.IsLoopback()) }

func status(err error) uint32 {
	switch {
	case err == nil:
		return 0
	case errors.Is(err, fs.ErrInvalid):
		return 1
	case errors.Is(err, fs.ErrNotExist), errors.Is(err, fs.ErrPermission):
		return 2
	default:
		return 3
	}
}

func respond(c net.Conn, code uint32, size uint64, body []byte) error {
	var header [16]byte
	copy(header[:], "NXN1")
	binary.LittleEndian.PutUint32(header[4:], code)
	binary.LittleEndian.PutUint64(header[8:], size)
	return writeResponse(c, header[:], body, time.Now)
}

// A write can return queued bytes together with a deadline error. Sample it
// regularly so a busy connection can finish, and a stalled one releases its slot.
func writeResponse(c net.Conn, header, body []byte, now func() time.Time) error {
	bufs := net.Buffers{header, body}
	start := now()
	idle := start.Add(10 * time.Second)
	if len(body) <= 16<<10 {
		if err := c.SetWriteDeadline(idle); err != nil {
			return err
		}
		_, err := bufs.WriteTo(c)
		return err
	}
	stop := start.Add(30 * time.Second)
	for len(bufs) > 0 {
		at := now()
		if !at.Before(idle) || !at.Before(stop) {
			return os.ErrDeadlineExceeded
		}
		next := at.Add(time.Second)
		if idle.Before(next) {
			next = idle
		}
		if stop.Before(next) {
			next = stop
		}
		if err := c.SetWriteDeadline(next); err != nil {
			return err
		}
		n, err := bufs.WriteTo(c) // consumes exactly the bytes reported written
		if err != nil && !errors.Is(err, os.ErrDeadlineExceeded) {
			return err
		}
		if n > 0 {
			idle = now().Add(10 * time.Second)
		} else if err == nil {
			return io.ErrNoProgress
		}
	}
	return nil
}

func (l *library) session(c net.Conn) {
	var current *imageFile
	var currentName string
	if l.meter != nil {
		l.meter.clients.Add(1)
		defer l.meter.clients.Add(-1)
	}
	defer func() {
		if current != nil {
			current.close()
		}
	}()
	var header [24]byte
	var buffer []byte
	for {
		// A paused game can keep its file open for hours between reads.
		var idleDeadline time.Time
		if current == nil {
			idleDeadline = time.Now().Add(5 * time.Minute)
		}
		if err := c.SetReadDeadline(idleDeadline); err != nil {
			return
		}
		if _, err := io.ReadFull(c, header[:1]); err != nil {
			return
		}
		if err := c.SetReadDeadline(time.Now().Add(10 * time.Second)); err != nil {
			return
		}
		if _, err := io.ReadFull(c, header[1:]); err != nil {
			return
		}
		if string(header[:4]) != "NXN1" {
			return
		}
		op := binary.LittleEndian.Uint32(header[4:])
		offset := binary.LittleEndian.Uint64(header[8:])
		size := binary.LittleEndian.Uint32(header[16:])
		var result error
		var length uint64
		var data []byte
		switch op {
		case openRequest, listRequest:
			if size == 0 || size > 0x300 {
				return
			}
			raw := make([]byte, size)
			if _, err := io.ReadFull(c, raw); err != nil {
				return
			}
			if op == openRequest && current != nil {
				current.close()
				current = nil
			}
			name, err := localName(string(raw))
			switch {
			case err != nil:
				result = err
			case op == listRequest:
				data, result = l.listing(name)
				length = uint64(len(data))
			default:
				result = l.checkGamePath(name)
				if result != nil {
					break
				}
				current, result = l.openImage(name)
				if result == nil {
					length = uint64(current.size)
					currentName = string(raw)
					if l.meter != nil {
						l.meter.open.Store(currentName)
					}
				}
			}
		case readRequest:
			if current == nil || size > maxRead {
				result = fs.ErrInvalid
				break
			}
			if cap(buffer) < int(size) {
				buffer = make([]byte, size)
			}
			data = buffer[:size]
			result = current.read(l, offset, data)
			if result == nil {
				length = uint64(size)
			}
			if result != nil && !errors.Is(result, fs.ErrInvalid) {
				current.close()
				current = nil
			}
		default:
			return
		}
		if result != nil {
			data = nil
			length = 0
			if l.meter != nil && (op == readRequest || status(result) == 3) {
				l.meter.failed.Add(1)
				l.meter.problem.Store(result.Error())
			}
			if status(result) == 3 {
				log.Printf("File read failed: %v", result)
			}
		}
		if err := respond(c, status(result), length, data); err != nil {
			return
		}
		if op == readRequest && result == nil && l.meter != nil {
			l.meter.sent.Add(length)
			l.meter.reads.Add(1)
		}
	}
}

// Open discovery and game reads before announcing readiness.
func serveLibrary(ctx context.Context, folder, bind string, port int, m *monitor, ready func(*net.TCPAddr)) error {
	root, err := os.OpenRoot(folder)
	if err != nil {
		return err
	}
	defer root.Close()
	l := &library{root: root, meter: m, pinned: make(map[string][]os.FileInfo)}
	listener, err := net.Listen("tcp4", net.JoinHostPort(bind, strconv.Itoa(port)))
	if err != nil {
		return fmt.Errorf("open TCP listener: %w", err)
	}
	defer listener.Close()
	addr := listener.Addr().(*net.TCPAddr)
	finder, err := net.ListenUDP("udp4", &net.UDPAddr{IP: addr.IP, Port: addr.Port})
	if err != nil {
		log.Printf("Automatic discovery unavailable (%v). Use the manual address.", err)
	} else {
		m.discovery.Store(true)
	}
	var workers sync.WaitGroup
	sessionCtx, cancel := context.WithCancel(ctx)
	closeAll := func() {
		listener.Close()
		if finder != nil {
			finder.Close()
		}
	}
	stop := context.AfterFunc(sessionCtx, closeAll)
	defer func() { cancel(); closeAll(); workers.Wait(); stop() }()
	if finder != nil {
		workers.Add(1)
		go func() {
			defer workers.Done()
			defer m.discovery.Store(false)
			var request [32]byte
			reply := []byte{'N', 'X', 'N', '1', '!', 0, 0}
			binary.LittleEndian.PutUint16(reply[5:], uint16(addr.Port))
			for {
				n, peer, err := finder.ReadFromUDP(request[:])
				if err != nil {
					if sessionCtx.Err() == nil {
						log.Printf("Discovery stopped (%v). Game reads remain available by IP.", err)
					}
					return
				}
				if string(request[:n]) == "NXN1?" && localPeer(peer.IP) {
					if _, err = finder.WriteToUDP(reply, peer); err != nil && sessionCtx.Err() == nil {
						log.Printf("Discovery reply: %v", err)
					}
				}
			}
		}()
	}
	ready(addr)
	slots := make(chan struct{}, 16)
	for {
		c, err := listener.Accept()
		if err != nil {
			if ctx.Err() != nil {
				return nil
			}
			return err
		}
		if !localPeer(c.RemoteAddr().(*net.TCPAddr).IP) {
			c.Close()
			continue
		}
		select {
		case slots <- struct{}{}:
			workers.Add(1)
			go func() {
				defer workers.Done()
				defer func() { <-slots }()
				stop := context.AfterFunc(sessionCtx, func() { c.Close() })
				defer stop()
				defer c.Close()
				l.session(c)
			}()
		default:
			c.Close()
		}
	}
}
