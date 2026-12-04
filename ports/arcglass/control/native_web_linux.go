//go:build linux

package main

import (
	"errors"
	"os"
	"syscall"
)

func validateNativeWebIdentity(info os.FileInfo) error {
	stat, ok := info.Sys().(*syscall.Stat_t)
	if !ok || stat.Uid != 0 || stat.Gid != 0 || stat.Nlink != 1 {
		return errors.New("native web asset identity refused")
	}
	return nil
}
func prepareNativeWebProcess() error {
	if err := prepareNativeProcess(); err != nil {
		return err
	}
	for resource, limit := range map[int]syscall.Rlimit{
		syscall.RLIMIT_CORE: {Cur: 0, Max: 0}, syscall.RLIMIT_NOFILE: {Cur: 64, Max: 64}, syscall.RLIMIT_CPU: {Cur: 3, Max: 4},
	} {
		if err := syscall.Setrlimit(resource, &limit); err != nil {
			return err
		}
	}
	return nil
}
