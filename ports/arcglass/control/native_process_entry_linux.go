package main

import (
	"os"
	"syscall"
)

func prepareNativeProcess() error {
	if _, _, err := syscall.AllThreadsSyscall6(syscall.SYS_PRCTL, 38, 1, 0, 0, 0, 0); err != 0 {
		return err
	}
	raw, err := os.ReadFile("/proc/self/status")
	if err != nil {
		return err
	}
	return validateNativeProcessStatus(string(raw))
}
