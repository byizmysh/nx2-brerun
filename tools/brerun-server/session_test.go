package main

import (
	"bytes"
	"encoding/binary"
	"net"
	"os"
	"testing"
	"time"
)

// Model one pause at an exact byte boundary of an otherwise ordinary OPEN/READ.
type pausedSession struct {
	net.Conn
	requests          *bytes.Reader
	replies           bytes.Buffer
	consumed, pauseAt int
	pause             time.Duration
	deadline          time.Time
	expired           bool
}

func (c *pausedSession) SetReadDeadline(deadline time.Time) error { c.deadline = deadline; return nil }
func (c *pausedSession) SetWriteDeadline(time.Time) error         { return nil }
func (c *pausedSession) Write(p []byte) (int, error)              { return c.replies.Write(p) }
func (c *pausedSession) Read(p []byte) (int, error) {
	if c.consumed == c.pauseAt && !c.deadline.IsZero() && time.Until(c.deadline) < c.pause {
		c.expired = true
		return 0, os.ErrDeadlineExceeded
	}
	n, err := c.requests.Read(p)
	c.consumed += n
	return n, err
}

func TestGameReadAfterPause(t *testing.T) {
	l, dir := testLibrary(t)
	put(t, dir, "Game/exefs/main", []byte("main"))
	put(t, dir, "Game/exefs/main.npdm", []byte("metadata"))
	put(t, dir, "Game/romfs.bin", []byte("game"))
	const path = "/Game/romfs.bin"
	var open, read [24]byte
	copy(open[:], "NXN1")
	copy(read[:], "NXN1")
	binary.LittleEndian.PutUint32(open[4:], openRequest)
	binary.LittleEndian.PutUint32(open[16:], uint32(len(path)))
	binary.LittleEndian.PutUint32(read[4:], readRequest)
	binary.LittleEndian.PutUint32(read[16:], 4)
	openBytes := append(open[:], path...)
	stream := append(openBytes, read[:]...)
	for _, test := range []struct {
		name    string
		at      int
		after   time.Duration
		replies int
		timeout bool
	}{
		{"ordinary read", -1, 0, 2, false},
		{"game paused between requests", len(openBytes), 6 * time.Minute, 2, false},
		{"unused connection", 0, 6 * time.Minute, 0, true},
		{"incomplete request after OPEN", len(openBytes) + 1, 11 * time.Second, 1, true},
	} {
		t.Run(test.name, func(t *testing.T) {
			c := &pausedSession{requests: bytes.NewReader(stream), pauseAt: test.at, pause: test.after}
			l.session(c)
			var reply [16]byte
			copy(reply[:], "NXN1")
			binary.LittleEndian.PutUint64(reply[8:], 4)
			want := bytes.Repeat(reply[:], test.replies)
			if test.replies == 2 {
				want = append(want, "game"...)
			}
			if !bytes.Equal(c.replies.Bytes(), want) || c.expired != test.timeout {
				t.Fatalf("replies %x, timeout %t; want %x, timeout %t", c.replies.Bytes(), c.expired, want, test.timeout)
			}
		})
	}
}
