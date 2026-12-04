//go:build !linux

package main

import "errors"

func prepareNativeProcess() error { return errors.New("native worker process policy requires Linux") }
