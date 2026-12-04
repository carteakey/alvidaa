package main

import (
	"context"
	"errors"
	"io"
	"net"
	"os"
	"path/filepath"
	"sync/atomic"
	"testing"
	"time"
)

func shortNativeServiceDir(t *testing.T) string {
	t.Helper()
	directory, err := os.MkdirTemp("/tmp", "ag-native-service-")
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { _ = os.RemoveAll(directory) })
	resolved, err := filepath.EvalSymlinks(directory)
	if err != nil {
		t.Fatal(err)
	}
	return resolved
}

func TestNativeControlDefaultOffAndExplicitPolicy(t *testing.T) {
	disabled := nativeServiceOptions{UID: -1}
	service, err := startNativeControl(nil, nil, disabled)
	if err != nil || service != nil {
		t.Fatal(service, err)
	}
	for _, o := range []nativeServiceOptions{{UID: 1}, {Directory: "/unused", UID: -1, PID: 3}, {Directory: "/unused", UID: 0, PID: 3}, {Directory: "/unused", UID: 501, PID: 0}} {
		if o.validate() == nil {
			t.Fatal("accepted partial policy", o)
		}
	}
	o := nativeServiceOptions{Directory: t.TempDir(), UID: int64(os.Getuid()), PID: os.Getpid()}
	if os.Getuid() == 0 {
		o.UID = 65534
	}
	backend := NativeBackendFunc(func(_ context.Context, c NativeCommand) NativeReply {
		return NativeReply{Command: c, Status: nativeRequested}
	})
	if _, err := startNativeControl(context.Background(), backend, o); err == nil {
		t.Fatal("unbounded lease")
	}
	long, cancel := context.WithTimeout(context.Background(), time.Hour)
	defer cancel()
	if _, err := startNativeControl(long, backend, o); err == nil {
		t.Fatal("oversized lease")
	}
	expired, stop := context.WithCancel(context.Background())
	stop()
	if _, err := startNativeControl(expired, backend, o); err == nil {
		t.Fatal("expired lease")
	}
}
func TestNativeControlOptInUsesOneBackendAndCleansExactSocket(t *testing.T) {
	if os.Getuid() == 0 {
		t.Skip("non-root native peer required")
	}
	directory := shortNativeServiceDir(t)
	if err := os.Chmod(directory, 0700); err != nil {
		t.Fatal(err)
	}
	ctx, cancel := context.WithTimeout(context.Background(), time.Second)
	defer cancel()
	var calls atomic.Uint32
	backend := NativeBackendFunc(func(_ context.Context, c NativeCommand) NativeReply {
		calls.Add(1)
		return NativeReply{Command: c, Status: nativeRequested, Reason: nativeReasonNone}
	})
	service, err := startNativeControl(ctx, backend, nativeServiceOptions{directory, int64(os.Getuid()), os.Getpid()})
	if err != nil {
		t.Fatal(err)
	}
	if calls.Load() != 0 {
		t.Fatal("startup dispatched a command")
	}
	connection, err := net.DialUnix("unix", nil, &net.UnixAddr{Name: filepath.Join(directory, "control.sock"), Net: "unix"})
	if err != nil {
		t.Fatal(err)
	}
	_ = connection.SetDeadline(time.Now().Add(time.Second))
	frame, err := encodeNativeRequest(nativeTestCommand())
	if err != nil {
		t.Fatal(err)
	}
	if _, err = connection.Write(frame[:]); err != nil {
		t.Fatal(err)
	}
	if err = connection.CloseWrite(); err != nil {
		t.Fatal(err)
	}
	reply, err := io.ReadAll(connection)
	connection.Close()
	if err != nil {
		t.Fatal(err)
	}
	got, err := decodeNativeReply(reply)
	if err != nil || got.Status != nativeRequested || calls.Load() != 1 {
		t.Fatal(got, err, calls.Load())
	}
	cleanup, stop := context.WithTimeout(context.Background(), time.Second)
	defer stop()
	if err = service.closeAndDrain(cleanup); err != nil {
		t.Fatal(err)
	}
	if _, err = os.Lstat(filepath.Join(directory, "control.sock")); !os.IsNotExist(err) {
		t.Fatal("socket cleanup unconfirmed", err)
	}
}
func TestNativeControlShutdownDoesNotClaimBlockedBackendDrained(t *testing.T) {
	if os.Getuid() == 0 {
		t.Skip("non-root native peer required")
	}
	directory := shortNativeServiceDir(t)
	_ = os.Chmod(directory, 0700)
	ctx, cancel := context.WithTimeout(context.Background(), time.Second)
	defer cancel()
	entered, release := make(chan struct{}), make(chan struct{})
	defer close(release)
	backend := NativeBackendFunc(func(_ context.Context, c NativeCommand) NativeReply {
		close(entered)
		<-release
		return NativeReply{Command: c, Status: nativeRequested}
	})
	service, err := startNativeControl(ctx, backend, nativeServiceOptions{directory, int64(os.Getuid()), os.Getpid()})
	if err != nil {
		t.Fatal(err)
	}
	connection, err := net.DialUnix("unix", nil, &net.UnixAddr{Name: filepath.Join(directory, "control.sock"), Net: "unix"})
	if err != nil {
		t.Fatal(err)
	}
	defer connection.Close()
	frame, _ := encodeNativeRequest(nativeTestCommand())
	_, _ = connection.Write(frame[:])
	_ = connection.CloseWrite()
	select {
	case <-entered:
	case <-time.After(time.Second):
		t.Fatal("backend did not enter")
	}
	cleanup, stop := context.WithTimeout(context.Background(), 30*time.Millisecond)
	defer stop()
	err = service.closeAndDrain(cleanup)
	if !errors.Is(err, context.DeadlineExceeded) {
		t.Fatal("blocked backend falsely drained", err)
	}
	// Storage/service references remain live until the owner releases the backend.
}
