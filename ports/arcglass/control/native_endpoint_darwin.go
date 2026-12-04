//go:build darwin

package main

import (
	"errors"
	"net"
	"runtime"
	"syscall"
	"unsafe"
)

// Exact host SDK sys/un.h, sys/ucred.h and sys/syslimits.h values. This only
// obtains Darwin kernel Unix-peer credentials, never a vendor native ABI.
type nativeDarwinXucred struct {
	Version, UID uint32
	Groups       int16
	Padding      uint16
	IDs          [16]uint32
}

func nativeUnixPeer(connection *net.UnixConn) (uint32, int, error) {
	raw, err := connection.SyscallConn()
	if err != nil {
		return 0, 0, err
	}
	var credential nativeDarwinXucred
	length := uint32(unsafe.Sizeof(credential))
	var inner error
	var pid int
	err = raw.Control(func(fd uintptr) {
		_, _, errno := syscall.Syscall6(syscall.SYS_GETSOCKOPT, fd, 0, 1, uintptr(unsafe.Pointer(&credential)), uintptr(unsafe.Pointer(&length)), 0)
		if errno != 0 {
			inner = errno
			return
		}
		pid, inner = syscall.GetsockoptInt(int(fd), 0, 2)
	})
	runtime.KeepAlive(&credential)
	runtime.KeepAlive(&length)
	if err != nil {
		return 0, 0, err
	}
	if inner != nil {
		return 0, 0, inner
	}
	if length != uint32(unsafe.Sizeof(credential)) || credential.Version != 0 || credential.Groups < 0 || credential.Groups > 16 {
		return 0, 0, errors.New("Darwin peer credential layout/version refused")
	}
	return credential.UID, pid, nil
}
