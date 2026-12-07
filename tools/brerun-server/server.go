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
	if err := c.SetWriteDeadline(time.Now().Add(10 * time.Second)); err != nil {
		return err
	}
	bufs := net.Buffers{header[:], body}
	_, err := bufs.WriteTo(c)
	return err
}

func (l *library) session(c net.Conn) {
	var current *imageFile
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
			if status(result) == 3 {
				log.Printf("File read failed: %v", result)
			}
		}
		if err := respond(c, status(result), length, data); err != nil {
			return
		}
	}
}

// Open discovery and game reads before announcing readiness.
func serveLibrary(ctx context.Context, folder, bind string, port int, ready func(*net.TCPAddr)) error {
	root, err := os.OpenRoot(folder)
	if err != nil {
		return err
	}
	defer root.Close()
	l := &library{root: root, pinned: make(map[string][]os.FileInfo)}
	listener, err := net.Listen("tcp4", net.JoinHostPort(bind, strconv.Itoa(port)))
	if err != nil {
		return fmt.Errorf("open TCP listener: %w", err)
	}
	defer listener.Close()
	addr := listener.Addr().(*net.TCPAddr)
	finder, err := net.ListenUDP("udp4", &net.UDPAddr{IP: addr.IP, Port: addr.Port})
	if err != nil {
		return fmt.Errorf("open UDP discovery: %w", err)
	}
	defer finder.Close()
	sessionCtx, cancel := context.WithCancel(ctx)
	stopListeners := context.AfterFunc(sessionCtx, func() { listener.Close(); finder.Close() })
	var workers sync.WaitGroup
	defer func() { cancel(); listener.Close(); finder.Close(); workers.Wait(); stopListeners() }()
	workers.Add(1)
	discoveryError := make(chan error, 1)
	go func() {
		defer workers.Done()
		var request [32]byte
		reply := []byte{'N', 'X', 'N', '1', '!', 0, 0}
		binary.LittleEndian.PutUint16(reply[5:], uint16(addr.Port))
		for {
			n, peer, err := finder.ReadFromUDP(request[:])
			if err != nil {
				discoveryError <- err
				cancel()
				return
			}
			if string(request[:n]) == "NXN1?" && localPeer(peer.IP) {
				if _, err = finder.WriteToUDP(reply, peer); err != nil && sessionCtx.Err() == nil {
					log.Printf("Discovery reply: %v", err)
				}
			}
		}
	}()
	ready(addr)
	slots := make(chan struct{}, 16)
	for {
		c, err := listener.Accept()
		if err != nil {
			if ctx.Err() != nil {
				return nil
			}
			select {
			case e := <-discoveryError:
				return e
			default:
				return err
			}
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
