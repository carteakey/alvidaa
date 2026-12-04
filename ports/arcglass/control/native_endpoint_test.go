package main

import (
	"bytes"
	"context"
	"errors"
	"net"
	"os"
	"os/exec"
	"path/filepath"
	"sync/atomic"
	"testing"
	"time"
)

func nativeEndpointDirectory(t *testing.T) string {
	t.Helper()
	directory, err := os.MkdirTemp("/tmp", "ag-ep-")
	if err != nil {
		t.Fatal(err)
	}
	directory, err = filepath.EvalSymlinks(directory)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { os.RemoveAll(directory); os.RemoveAll(directory + ".moved") })
	return directory
}
func ownNativePeer() NativePeerPolicy {
	return NativePeerPolicy{UID: uint32(os.Geteuid()), PID: os.Getpid()}
}
func TestNativeEndpointRejectsUnsafeDirectoryWithoutCreatingSocket(t *testing.T) {
	directory := nativeEndpointDirectory(t)
	for _, path := range []string{"relative", directory + "/.", directory + "/../" + filepath.Base(directory), "/"} {
		if endpoint, err := NewNativePrivateEndpoint(path, ownNativePeer()); err == nil {
			endpoint.Close()
			t.Fatalf("accepted %s", path)
		}
	}
	for _, mode := range []os.FileMode{0755, 0701, 0700 | os.ModeSticky, 0700 | os.ModeSetgid} {
		if err := os.Chmod(directory, mode); err != nil {
			t.Fatal(err)
		}
		actual, err := os.Lstat(directory)
		if err != nil {
			t.Fatal(err)
		}
		// Some kernels/filesystems strip a requested SGID bit when the caller
		// is not in the directory group. Exercise policy on actual metadata,
		// not a chmod request the kernel declined to preserve.
		if actual.Mode().Perm() == 0700 && actual.Mode()&(os.ModeSetuid|os.ModeSetgid|os.ModeSticky) == 0 {
			t.Logf("requested unsafe mode %v was stripped to private0700", mode)
			continue
		}
		if endpoint, err := NewNativePrivateEndpoint(directory, ownNativePeer()); err == nil {
			endpoint.Close()
			t.Fatalf("accepted mode %v", mode)
		}
	}
	if err := os.Chmod(directory, 0700); err != nil {
		t.Fatal(err)
	}
	if _, err := os.Lstat(filepath.Join(directory, "control.sock")); !errors.Is(err, os.ErrNotExist) {
		t.Fatal("unsafe directory created entry", err)
	}
	if endpoint, err := NewNativePrivateEndpoint(directory, NativePeerPolicy{PID: -1}); err == nil {
		endpoint.Close()
		t.Fatal("negative PID policy")
	}
}
func TestNativeEndpointRejectsSymlinkComponentsAndExistingEntries(t *testing.T) {
	directory := nativeEndpointDirectory(t)
	link := directory + "-link"
	t.Cleanup(func() { os.Remove(link) })
	if err := os.Symlink(directory, link); err != nil {
		t.Fatal(err)
	}
	if endpoint, err := NewNativePrivateEndpoint(link, ownNativePeer()); err == nil {
		endpoint.Close()
		t.Fatal("final symlink accepted")
	}
	child := filepath.Join(directory, "child")
	if err := os.Mkdir(child, 0700); err != nil {
		t.Fatal(err)
	}
	if endpoint, err := NewNativePrivateEndpoint(filepath.Join(link, "child"), ownNativePeer()); err == nil {
		endpoint.Close()
		t.Fatal("ancestor symlink accepted")
	}
	path := filepath.Join(directory, "control.sock")
	original := []byte("owned existing entry")
	if err := os.WriteFile(path, original, 0600); err != nil {
		t.Fatal(err)
	}
	if endpoint, err := NewNativePrivateEndpoint(directory, ownNativePeer()); err == nil {
		endpoint.Close()
		t.Fatal("existing regular entry accepted")
	}
	if data, err := os.ReadFile(path); err != nil || !bytes.Equal(data, original) {
		t.Fatal(data, err)
	}
	if err := os.Remove(path); err != nil {
		t.Fatal(err)
	}
	if err := os.Symlink(child, path); err != nil {
		t.Fatal(err)
	}
	if endpoint, err := NewNativePrivateEndpoint(directory, ownNativePeer()); err == nil {
		endpoint.Close()
		t.Fatal("existing symlink accepted")
	}
	if target, err := os.Readlink(path); err != nil || target != child {
		t.Fatal(target, err)
	}
}
func TestNativeEndpointAuthenticatesKernelUIDAndPIDBeforeDispatch(t *testing.T) {
	directory := nativeEndpointDirectory(t)
	endpoint, err := NewNativePrivateEndpoint(directory, ownNativePeer())
	if err != nil {
		t.Fatal(err)
	}
	if info, err := os.Lstat(endpoint.Path()); err != nil || info.Mode().Perm() != 0600 {
		endpoint.Close()
		t.Fatal(info, err)
	}
	var calls atomic.Int32
	server, err := NewNativeServer(NativeBackendFunc(func(ctx context.Context, command NativeCommand) NativeReply {
		calls.Add(1)
		return NativeReply{Command: command, Status: nativeRequested, Reason: nativeReasonNone}
	}), time.Second, time.Second, time.Second)
	if err != nil {
		endpoint.Close()
		t.Fatal(err)
	}
	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	done := make(chan error, 1)
	go func() { done <- server.Serve(ctx, endpoint) }()
	connection, err := net.DialUnix("unix", nil, &net.UnixAddr{Name: endpoint.Path(), Net: "unix"})
	if err != nil {
		cancel()
		t.Fatal(err)
	}
	uid, pid, err := nativeUnixPeer(connection)
	if err != nil || uid != uint32(os.Geteuid()) || pid != os.Getpid() {
		connection.Close()
		cancel()
		t.Fatalf("kernel peer: uid%d pid%d err%v", uid, pid, err)
	}
	request := nativeTestCommand()
	frame, _ := encodeNativeRequest(request)
	writeNativeTest(t, connection, frame[:], true)
	reply := readNativeTest(t, connection)
	connection.Close()
	if reply.Command != request || reply.Status != nativeRequested || calls.Load() != 1 || endpoint.Rejected() != 0 {
		cancel()
		t.Fatal(reply, calls.Load(), endpoint.Rejected())
	}
	cancel()
	select {
	case err := <-done:
		if err != nil {
			t.Fatal(err)
		}
	case <-time.After(2 * time.Second):
		t.Fatal("endpoint Serve did not stop")
	}
	drain, stop := context.WithTimeout(context.Background(), time.Second)
	defer stop()
	if err := server.Drain(drain); err != nil {
		t.Fatal(err)
	}
	if err := endpoint.Close(); err != nil {
		t.Fatal(err)
	}
	if _, err := os.Lstat(endpoint.Path()); !errors.Is(err, os.ErrNotExist) {
		t.Fatal("owned socket not removed", err)
	}
}
func TestNativeEndpointRejectsWrongPeerBeforeAnyBackendCall(t *testing.T) {
	for _, kind := range []string{"uid", "pid"} {
		t.Run(kind, func(t *testing.T) {
			directory := nativeEndpointDirectory(t)
			policy := ownNativePeer()
			if kind == "uid" {
				policy.UID++
			} else {
				policy.PID++
			}
			endpoint, err := NewNativePrivateEndpoint(directory, policy)
			if err != nil {
				t.Fatal(err)
			}
			var calls atomic.Int32
			server, err := NewNativeServer(NativeBackendFunc(func(ctx context.Context, command NativeCommand) NativeReply {
				calls.Add(1)
				return NativeReply{Command: command}
			}), time.Second, time.Second, time.Second)
			if err != nil {
				endpoint.Close()
				t.Fatal(err)
			}
			ctx, cancel := context.WithCancel(context.Background())
			defer cancel()
			done := make(chan error, 1)
			go func() { done <- server.Serve(ctx, endpoint) }()
			for i := 0; i < 2; i++ {
				connection, err := net.DialUnix("unix", nil, &net.UnixAddr{Name: endpoint.Path(), Net: "unix"})
				if err != nil {
					t.Fatal(err)
				}
				connection.SetDeadline(time.Now().Add(time.Second))
				frame, _ := encodeNativeRequest(nativeTestCommand())
				connection.Write(frame[:])
				connection.CloseWrite()
				var read [1]byte
				n, _ := connection.Read(read[:])
				connection.Close()
				if n != 0 {
					t.Fatal("unadmitted peer received a reply")
				}
			}
			cancel()
			select {
			case err := <-done:
				if err != nil {
					t.Fatal("peer rejection killed service", err)
				}
			case <-time.After(2 * time.Second):
				t.Fatal("bad peer not rejected")
			}
			drain, stop := context.WithTimeout(context.Background(), time.Second)
			defer stop()
			if err := server.Drain(drain); err != nil {
				t.Fatal(err)
			}
			if calls.Load() != 0 || endpoint.Rejected() != 2 {
				t.Fatal("peer reached backend", calls.Load(), endpoint.Rejected())
			}
		})
	}
}

func TestNativeEndpointWrongPIDThenMatchingPeerKeepsServiceAlive(t *testing.T) {
	if path := os.Getenv("ARCGLASS_ENDPOINT_REJECT_CHILD"); path != "" {
		connection, err := net.DialUnix("unix", nil, &net.UnixAddr{Name: path, Net: "unix"})
		if err != nil {
			t.Fatal(err)
		}
		defer connection.Close()
		connection.SetDeadline(time.Now().Add(time.Second))
		frame, _ := encodeNativeRequest(nativeTestCommand())
		connection.Write(frame[:])
		connection.CloseWrite()
		var one [1]byte
		n, err := connection.Read(one[:])
		if n != 0 || err == nil {
			t.Fatal("foreign-PID child was not refused", n, err)
		}
		return
	}
	directory := nativeEndpointDirectory(t)
	endpoint, err := NewNativePrivateEndpoint(directory, ownNativePeer())
	if err != nil {
		t.Fatal(err)
	}
	var calls atomic.Int32
	server, err := NewNativeServer(NativeBackendFunc(func(ctx context.Context, command NativeCommand) NativeReply {
		calls.Add(1)
		return NativeReply{Command: command, Status: nativeRequested, Reason: nativeReasonNone}
	}), time.Second, time.Second, time.Second)
	if err != nil {
		endpoint.Close()
		t.Fatal(err)
	}
	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	done := make(chan error, 1)
	go func() { done <- server.Serve(ctx, endpoint) }()
	executable, err := os.Executable()
	if err != nil {
		t.Fatal(err)
	}
	child := exec.Command(executable, "-test.run=^TestNativeEndpointWrongPIDThenMatchingPeerKeepsServiceAlive$", "-test.count=1")
	child.Env = append(os.Environ(), "ARCGLASS_ENDPOINT_REJECT_CHILD="+endpoint.Path())
	if output, err := child.CombinedOutput(); err != nil {
		t.Fatalf("foreign-PID child: %v %s", err, output)
	}
	connection, err := net.DialUnix("unix", nil, &net.UnixAddr{Name: endpoint.Path(), Net: "unix"})
	if err != nil {
		t.Fatal(err)
	}
	frame, _ := encodeNativeRequest(nativeTestCommand())
	writeNativeTest(t, connection, frame[:], true)
	reply := readNativeTest(t, connection)
	connection.Close()
	if reply.Status != nativeRequested || calls.Load() != 1 || endpoint.Rejected() != 1 {
		t.Fatal(reply, calls.Load(), endpoint.Rejected())
	}
	cancel()
	select {
	case err := <-done:
		if err != nil {
			t.Fatal(err)
		}
	case <-time.After(2 * time.Second):
		t.Fatal("endpoint Serve did not stop")
	}
	drain, stop := context.WithTimeout(context.Background(), time.Second)
	defer stop()
	if err := server.Drain(drain); err != nil {
		t.Fatal(err)
	}
}
func TestNativeEndpointClosePreservesReplacedEntryAndMovedSocket(t *testing.T) {
	for _, replacement := range []string{"file", "symlink"} {
		t.Run(replacement, func(t *testing.T) {
			directory := nativeEndpointDirectory(t)
			endpoint, err := NewNativePrivateEndpoint(directory, ownNativePeer())
			if err != nil {
				t.Fatal(err)
			}
			path := endpoint.Path()
			moved := filepath.Join(directory, "moved.sock")
			if err := os.Rename(path, moved); err != nil {
				endpoint.Close()
				t.Fatal(err)
			}
			if replacement == "file" {
				err = os.WriteFile(path, []byte("replacement"), 0600)
				if err == nil {
					// Set the sentinel mode explicitly, including under a private umask.
					err = os.Chmod(path, 0640)
				}
			} else {
				err = os.Symlink("moved.sock", path)
			}
			if err != nil {
				endpoint.Close()
				t.Fatal(err)
			}
			if err := endpoint.Close(); err == nil {
				t.Fatal("changed endpoint not reported")
			}
			if _, err := os.Lstat(moved); err != nil {
				t.Fatal("renamed owned socket removed", err)
			}
			if replacement == "file" {
				data, err := os.ReadFile(path)
				info, _ := os.Lstat(path)
				if err != nil || string(data) != "replacement" || info.Mode().Perm() != 0640 {
					t.Fatal("replacement modified", string(data), err)
				}
			} else if target, err := os.Readlink(path); err != nil || target != "moved.sock" {
				t.Fatal("replacement symlink removed", target, err)
			}
		})
	}
}
func TestNativeEndpointParentReplacementRefusesAdmissionAndCleanup(t *testing.T) {
	directory := nativeEndpointDirectory(t)
	endpoint, err := NewNativePrivateEndpoint(directory, ownNativePeer())
	if err != nil {
		t.Fatal(err)
	}
	if err := os.Rename(directory, directory+".moved"); err != nil {
		endpoint.Close()
		t.Fatal(err)
	}
	if err := os.Mkdir(directory, 0700); err != nil {
		endpoint.Close()
		t.Fatal(err)
	}
	path := filepath.Join(directory, "control.sock")
	if err := os.WriteFile(path, []byte("replacement parent"), 0600); err != nil {
		endpoint.Close()
		t.Fatal(err)
	}
	if connection, err := endpoint.Accept(); err == nil {
		connection.Close()
		t.Fatal("changed parent accepted")
	}
	if err := endpoint.Close(); err == nil {
		t.Fatal("changed parent not reported")
	}
	if data, err := os.ReadFile(path); err != nil || string(data) != "replacement parent" {
		t.Fatal(data, err)
	}
	if _, err := os.Lstat(filepath.Join(directory+".moved", "control.sock")); err != nil {
		t.Fatal("moved namespace removed", err)
	}
}
func TestNativeEndpointChangedPermissionsCannotAdmitOrBeSilentlyCleaned(t *testing.T) {
	for _, changed := range []string{"directory", "socket"} {
		t.Run(changed, func(t *testing.T) {
			directory := nativeEndpointDirectory(t)
			endpoint, err := NewNativePrivateEndpoint(directory, ownNativePeer())
			if err != nil {
				t.Fatal(err)
			}
			path := endpoint.Path()
			target, mode := path, os.FileMode(0666)
			if changed == "directory" {
				target, mode = directory, 0755
			}
			if err := os.Chmod(target, mode); err != nil {
				endpoint.Close()
				t.Fatal(err)
			}
			if connection, err := endpoint.Accept(); err == nil {
				connection.Close()
				t.Fatal("changed permissions admitted")
			}
			if err := endpoint.Close(); err == nil {
				t.Fatal("changed permissions not reported")
			}
			if _, err := os.Lstat(path); err != nil {
				t.Fatal("changed namespace unexpectedly removed", err)
			}
		})
	}
}

// The listener wrapper must never parse data itself or expose a rejected peer.
var _ net.Listener = (*NativePrivateEndpoint)(nil)
