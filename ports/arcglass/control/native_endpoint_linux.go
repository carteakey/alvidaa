//go:build linux

package main

import (
	"net"
	"syscall"
)

func nativeUnixPeer(connection *net.UnixConn) (uint32, int, error) {
	raw, err := connection.SyscallConn()
	if err != nil {
		return 0, 0, err
	}
	var credential *syscall.Ucred
	var inner error
	err = raw.Control(func(fd uintptr) {
		credential, inner = syscall.GetsockoptUcred(int(fd), syscall.SOL_SOCKET, syscall.SO_PEERCRED)
	})
	if err != nil {
		return 0, 0, err
	}
	if inner != nil {
		return 0, 0, inner
	}
	return credential.Uid, int(credential.Pid), nil
}
