//go:build linux

package main

import (
	"syscall"
	"unsafe"
)

// Shared with evdev CLOCK_MONOTONIC and Node's process.hrtime. This clock
// is sampled for the HTML response during finite performance trials only.
func deviceResponseMicros() int64 {
	var ts syscall.Timespec
	_, _, e := syscall.RawSyscall(syscall.SYS_CLOCK_GETTIME, 1, uintptr(unsafe.Pointer(&ts)), 0)
	if e != 0 {
		return 0
	}
	return ts.Nano() / 1000
}
