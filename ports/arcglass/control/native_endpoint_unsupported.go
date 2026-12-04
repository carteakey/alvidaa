//go:build !linux && !darwin

package main

import (
	"errors"
	"net"
)

func nativeUnixPeer(*net.UnixConn) (uint32, int, error) {
	return 0, 0, errors.New("native Unix peer credentials unsupported on this host")
}
