//go:build !linux

package main

import (
	"errors"
	"os"
)

func validateNativeWebIdentity(os.FileInfo) error {
	return errors.New("native web asset host requires Linux")
}
func prepareNativeWebProcess() error { return errors.New("native web control host requires Linux") }
