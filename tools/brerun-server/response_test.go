package main

import (
	"bytes"
	"errors"
	"net"
	"os"
	"testing"
	"time"
)

// Accept bytes at a constant rate until the receiver pauses or disconnects.
// As on TCP, Write may return both a positive count and a deadline error.
type pacedReceiver struct {
	net.Conn
	at, deadline time.Time
	cost         time.Duration
	accept       int
	disconnect   bool
	wire         bytes.Buffer
}

func (c *pacedReceiver) SetWriteDeadline(d time.Time) error { c.deadline = d; return nil }
func (c *pacedReceiver) Write(p []byte) (int, error) {
	n := min(len(p), c.accept-c.wire.Len(), int(c.deadline.Sub(c.at)/c.cost))
	c.wire.Write(p[:n])
	c.at = c.at.Add(time.Duration(n) * c.cost)
	if n == len(p) {
		return n, nil
	}
	if c.disconnect && c.wire.Len() == c.accept {
		return n, net.ErrClosed
	}
	c.at = c.deadline
	return n, os.ErrDeadlineExceeded
}

func TestResponseWriteProgress(t *testing.T) {
	header := []byte("NXN1 response...")
	const large = 256 << 10
	const unlimited = 1 << 20
	for _, tt := range []struct {
		name         string
		size, accept int
		cost         time.Duration
		wantErr      error
		maxElapsed   time.Duration
	}{
		{"steady progress beyond 10 seconds", large, unlimited, 80 * time.Microsecond, nil, 30 * time.Second},
		{"receiver never reads", large, 0, time.Microsecond, os.ErrDeadlineExceeded, 10 * time.Second},
		{"receiver pauses after bytes", large, 128, time.Microsecond, os.ErrDeadlineExceeded, 11 * time.Second},
		{"steady progress beyond hard limit", large, unlimited, 200 * time.Microsecond, os.ErrDeadlineExceeded, 30 * time.Second},
		{"short reply has a single deadline", 1024, unlimited, 20 * time.Millisecond, os.ErrDeadlineExceeded, 10 * time.Second},
		{"disconnected mid-response", large, 128, time.Microsecond, net.ErrClosed, time.Millisecond},
	} {
		t.Run(tt.name, func(t *testing.T) {
			body := make([]byte, tt.size)
			for i := range body {
				body[i] = byte(i % 251)
			}
			start := time.Unix(100, 0)
			c := &pacedReceiver{at: start, cost: tt.cost, accept: tt.accept, disconnect: tt.wantErr == net.ErrClosed}
			err := writeResponse(c, header, body, func() time.Time { return c.at })
			elapsed := c.at.Sub(start)
			if !errors.Is(err, tt.wantErr) || elapsed > tt.maxElapsed {
				t.Fatalf("after %v: got %v; want %v within %v", elapsed, err, tt.wantErr, tt.maxElapsed)
			}
			all := append(bytes.Clone(header), body...)
			n := c.wire.Len()
			if !bytes.Equal(c.wire.Bytes(), all[:n]) || (n == len(all)) != (err == nil) {
				t.Fatalf("incorrect response after %d bytes", n)
			}
			if errors.Is(err, os.ErrDeadlineExceeded) && elapsed < tt.maxElapsed-time.Second {
				t.Fatalf("timed out too early after %v", elapsed)
			}
		})
	}
}
