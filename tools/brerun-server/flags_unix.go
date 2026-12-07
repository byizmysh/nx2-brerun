//go:build !windows

// SPDX-License-Identifier: GPL-2.0-or-later
package main

import "syscall"

// If an entry changes into a pipe between stat and open, do not block.
const regularOpenFlags = syscall.O_NONBLOCK
