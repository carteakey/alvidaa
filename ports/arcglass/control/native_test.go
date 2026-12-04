package main

import (
	"context"
	"encoding/hex"
	"encoding/json"
	"errors"
	"io"
	"math"
	"net"
	"os"
	"path/filepath"
	"reflect"
	"runtime"
	"strings"
	"sync"
	"sync/atomic"
	"testing"
	"time"
)

func nativeTestCommand() NativeCommand {
	return NativeCommand{Opcode: nativeLaunchApp, Token: math.MaxUint64, Epoch: 0x8000000000000001,
		Revision: 0x0102030405060708, Target: "tv.arcglass:app-1_test"}
}
func TestNativeRequestRoundTripGoldenAndBounds(t *testing.T) {
	command := nativeTestCommand()
	frame, err := encodeNativeRequest(command)
	if err != nil {
		t.Fatal(err)
	}
	if got := hex.EncodeToString(frame[:32]); got != "4147433101000000ffffffffffffffff80000000000000010102030405060708" {
		t.Fatal(got)
	}
	if decoded, err := decodeNativeRequest(frame[:]); err != nil || decoded != command {
		t.Fatal(decoded, err)
	}
	for _, command := range []NativeCommand{
		{Opcode: nativeLaunchApp, Token: 1, Epoch: 1, Revision: 1, Target: strings.Repeat("A", 95)},
		{Opcode: nativeSwitchSource, Token: 2, Epoch: 3, Revision: 4, Target: "HDMI3"},
		{Opcode: nativeStockSettings, Token: 3, Epoch: 4, Revision: 5},
		{Opcode: nativeStockHome, Token: 4, Epoch: 5, Revision: 6},
	} {
		frame, err := encodeNativeRequest(command)
		if err != nil {
			t.Fatal(command, err)
		}
		if decoded, err := decodeNativeRequest(frame[:]); err != nil || decoded != command {
			t.Fatal(decoded, err)
		}
	}
}
func TestNativeRequestRejectsMalformedWithoutPartialOutput(t *testing.T) {
	valid, _ := encodeNativeRequest(nativeTestCommand())
	mutations := map[string]func([]byte){
		"magic": func(b []byte) { b[0] = 'X' }, "opcode": func(b []byte) { b[4] = 5 },
		"reserved5": func(b []byte) { b[5] = 1 }, "reserved6": func(b []byte) { b[6] = 1 },
		"reserved7": func(b []byte) { b[7] = 1 },
		"token":     func(b []byte) { clear(b[8:16]) },
		"epoch":     func(b []byte) { clear(b[16:24]) },
		"revision":  func(b []byte) { clear(b[24:32]) },
		"empty":     func(b []byte) { clear(b[32:]) },
		"slash":     func(b []byte) { b[32] = '/' },
		"nonascii":  func(b []byte) { b[32] = 255 },
		"space":     func(b []byte) { b[32] = ' ' },
		"padding":   func(b []byte) { b[127] = 'x' },
		"noterm": func(b []byte) {
			for i := 32; i < 128; i++ {
				b[i] = 'a'
			}
		},
		"menuTarget": func(b []byte) { b[4] = nativeStockSettings },
	}
	for name, mutate := range mutations {
		t.Run(name, func(t *testing.T) {
			frame := append([]byte(nil), valid[:]...)
			mutate(frame)
			if decoded, err := decodeNativeRequest(frame); err == nil || decoded != (NativeCommand{}) {
				t.Fatal(decoded, err)
			}
		})
	}
	for _, length := range []int{0, 1, 127, 129, 256} {
		frame := make([]byte, length)
		copy(frame, valid[:])
		if decoded, err := decodeNativeRequest(frame); err == nil || decoded != (NativeCommand{}) {
			t.Fatal(length, decoded, err)
		}
	}
	for _, target := range []string{"", strings.Repeat("a", 96), "a b", "a/b", "a\x00b", "é"} {
		command := nativeTestCommand()
		command.Target = target
		if frame, err := encodeNativeRequest(command); err == nil || frame != ([128]byte{}) {
			t.Fatal(target, err)
		}
	}
}
func TestNativeReplyExactStatusReasonAndEcho(t *testing.T) {
	for status := byte(0); status < 7; status++ {
		for reason := byte(0); reason < 7; reason++ {
			reply := NativeReply{Command: nativeTestCommand(), Status: status, Reason: reason}
			frame, err := encodeNativeReply(reply)
			if validNativeResult(status, reason) {
				if err != nil {
					t.Fatal(reply, err)
				}
				decoded, err := decodeNativeReply(frame[:])
				if err != nil || decoded != reply || frame[7] != 0 {
					t.Fatal(decoded, err)
				}
			} else if err == nil || frame != ([128]byte{}) {
				t.Fatal("accepted unknown result", reply)
			}
		}
	}
	valid, _ := encodeNativeReply(NativeReply{Command: nativeTestCommand(), Status: nativeRequested})
	for _, position := range []int{0, 5, 6, 7, 127} {
		frame := valid
		frame[position] = 255
		if decoded, err := decodeNativeReply(frame[:]); err == nil || decoded != (NativeReply{}) {
			t.Fatal(position, decoded, err)
		}
	}
}

type nativeTestServer struct {
	server *NativeServer
	path   string
	cancel context.CancelFunc
	done   chan error
}

func startNativeTestServer(t *testing.T, backend NativeBackend, read, operation time.Duration) nativeTestServer {
	t.Helper()
	// A short, owner-only directory avoids macOS's small Unix-socket path cap.
	directory, err := os.MkdirTemp("/tmp", "ag-native-")
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { os.RemoveAll(directory) })
	path := filepath.Join(directory, "control.sock")
	listener, err := net.ListenUnix("unix", &net.UnixAddr{Name: path, Net: "unix"})
	if err != nil {
		t.Fatal(err)
	}
	if err := os.Chmod(path, 0o600); err != nil {
		listener.Close()
		t.Fatal(err)
	}
	server, err := NewNativeServer(backend, read, operation, time.Second)
	if err != nil {
		listener.Close()
		t.Fatal(err)
	}
	ctx, cancel := context.WithCancel(context.Background())
	done := make(chan error, 1)
	go func() { done <- server.Serve(ctx, listener) }()
	select {
	case <-server.Started():
	case <-time.After(time.Second):
		t.Fatal("native Serve did not take ownership")
	}
	t.Cleanup(func() {
		cancel()
		select {
		case <-done:
		case <-time.After(2 * time.Second):
			t.Error("native Serve did not terminate")
		}
	})
	return nativeTestServer{server: server, path: path, cancel: cancel, done: done}
}
func dialNativeTest(t *testing.T, server nativeTestServer) *net.UnixConn {
	t.Helper()
	connection, err := net.DialUnix("unix", nil, &net.UnixAddr{Name: server.path, Net: "unix"})
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { connection.Close() })
	connection.SetDeadline(time.Now().Add(2 * time.Second))
	return connection
}
func writeNativeTest(t *testing.T, connection *net.UnixConn, frame []byte, finish bool) {
	t.Helper()
	for written := 0; written < len(frame); {
		n, err := connection.Write(frame[written:])
		if err != nil {
			t.Fatal(err)
		}
		written += n
	}
	if finish {
		if err := connection.CloseWrite(); err != nil {
			t.Fatal(err)
		}
	}
}
func readNativeTest(t *testing.T, connection *net.UnixConn) NativeReply {
	t.Helper()
	var frame [128]byte
	if _, err := io.ReadFull(connection, frame[:]); err != nil {
		t.Fatal(err)
	}
	reply, err := decodeNativeReply(frame[:])
	if err != nil {
		t.Fatal(err)
	}
	var extra [1]byte
	if n, err := connection.Read(extra[:]); n != 0 || err != io.EOF {
		t.Fatal("reply was not one frame and EOF", n, err)
	}
	return reply
}
func waitNativeIdle(t *testing.T, server *NativeServer) {
	t.Helper()
	deadline := time.Now().Add(time.Second)
	for len(server.busy) != 0 {
		if time.Now().After(deadline) {
			t.Fatal("native worker remained busy")
		}
		runtime.Gosched()
	}
}
func closeNativeTest(t *testing.T, server nativeTestServer) {
	t.Helper()
	server.cancel()
	ctx, cancel := context.WithTimeout(context.Background(), time.Second)
	defer cancel()
	if err := server.server.Drain(ctx); err != nil {
		t.Fatal(err)
	}
}
func TestNativeServerExecutesOneHalfClosedRequestAndEchoesOriginal(t *testing.T) {
	var calls atomic.Int32
	server := startNativeTestServer(t, NativeBackendFunc(func(_ context.Context, command NativeCommand) NativeReply {
		calls.Add(1)
		return NativeReply{Command: command, Status: nativeRequested}
	}), time.Second, time.Second)
	command := nativeTestCommand()
	frame, _ := encodeNativeRequest(command)
	connection := dialNativeTest(t, server)
	writeNativeTest(t, connection, frame[:], true)
	reply := readNativeTest(t, connection)
	if reply.Command != command || reply.Status != nativeRequested || calls.Load() != 1 {
		t.Fatal(reply, calls.Load())
	}
	closeNativeTest(t, server)
}
func TestNativeServerRejectsTrailingTruncatedMalformedAndMissingEOF(t *testing.T) {
	var calls atomic.Int32
	server := startNativeTestServer(t, NativeBackendFunc(func(_ context.Context, command NativeCommand) NativeReply {
		calls.Add(1)
		return NativeReply{Command: command, Status: nativeRequested}
	}), 30*time.Millisecond, time.Second)
	frame, _ := encodeNativeRequest(nativeTestCommand())
	for _, tc := range []struct {
		name   string
		frame  []byte
		finish bool
	}{
		{"truncated", frame[:127], true},
		{"trailing", append(append([]byte(nil), frame[:]...), 1), true},
		{"twoframes", append(append([]byte(nil), frame[:]...), frame[:]...), true},
		{"malformed", make([]byte, 128), true},
		{"missingEOF", frame[:], false},
	} {
		t.Run(tc.name, func(t *testing.T) {
			waitNativeIdle(t, server.server)
			connection := dialNativeTest(t, server)
			writeNativeTest(t, connection, tc.frame, tc.finish)
			var reply [128]byte
			if n, err := connection.Read(reply[:]); n != 0 || err == nil {
				t.Fatal("invalid request received reply", n, err)
			}
		})
	}
	if calls.Load() != 0 {
		t.Fatal(calls.Load())
	}
	closeNativeTest(t, server)
}
func TestNativeServerTimeoutKeepsBusyUntilBackendReturnsAndDrainIsExplicit(t *testing.T) {
	entered, release := make(chan struct{}), make(chan struct{})
	var once sync.Once
	t.Cleanup(func() { once.Do(func() { close(release) }) })
	var calls atomic.Int32
	server := startNativeTestServer(t, NativeBackendFunc(func(_ context.Context, command NativeCommand) NativeReply {
		calls.Add(1)
		close(entered)
		<-release // Deliberately uncooperative injected worker.
		return NativeReply{Command: command, Status: nativeRequested}
	}), time.Second, 30*time.Millisecond)
	frame, _ := encodeNativeRequest(nativeTestCommand())
	connection := dialNativeTest(t, server)
	writeNativeTest(t, connection, frame[:], true)
	<-entered
	reply := readNativeTest(t, connection)
	if reply.Status != nativeUncertain || reply.Reason != nativeReasonDeadline || len(server.server.busy) != 1 {
		t.Fatal(reply, len(server.server.busy))
	}
	second := dialNativeTest(t, server)
	var probe [1]byte
	if n, err := second.Read(probe[:]); n != 0 || err == nil {
		t.Fatal("busy native worker accepted another client", n, err)
	}
	server.cancel()
	ctx, cancel := context.WithTimeout(context.Background(), 30*time.Millisecond)
	defer cancel()
	if err := server.server.Drain(ctx); !errors.Is(err, context.DeadlineExceeded) {
		t.Fatal("unreturned backend falsely drained", err)
	}
	once.Do(func() { close(release) })
	closeNativeTest(t, server)
	if calls.Load() != 1 {
		t.Fatal(calls.Load())
	}
}
func TestNativeServerCancellationClosesUnfinishedReadWithoutBackend(t *testing.T) {
	var calls atomic.Int32
	server := startNativeTestServer(t, NativeBackendFunc(func(_ context.Context, command NativeCommand) NativeReply {
		calls.Add(1)
		return NativeReply{Command: command, Status: nativeRequested}
	}), time.Second, time.Second)
	connection := dialNativeTest(t, server)
	writeNativeTest(t, connection, []byte("AGC1"), false)
	closeNativeTest(t, server)
	var reply [1]byte
	if n, err := connection.Read(reply[:]); n != 0 || err == nil || calls.Load() != 0 {
		t.Fatal(n, err, calls.Load())
	}
}
func TestNativeServerRejectsInvalidLifetimeAndBackendResult(t *testing.T) {
	backend := NativeBackendFunc(func(_ context.Context, command NativeCommand) NativeReply {
		return NativeReply{Command: command, Status: 255, Reason: 255}
	})
	for _, durations := range [][3]time.Duration{{0, 1, 1}, {1, 0, 1}, {1, 1, 0}, {6 * time.Second, 1, 1}, {1, 16 * time.Second, 1}, {1, 1, 6 * time.Second}} {
		if _, err := NewNativeServer(backend, durations[0], durations[1], durations[2]); err == nil {
			t.Fatal(durations)
		}
	}
	if _, err := NewNativeServer(nil, time.Second, time.Second, time.Second); err == nil {
		t.Fatal("nil backend accepted")
	}
	server := startNativeTestServer(t, backend, time.Second, time.Second)
	frame, _ := encodeNativeRequest(nativeTestCommand())
	connection := dialNativeTest(t, server)
	writeNativeTest(t, connection, frame[:], true)
	reply := readNativeTest(t, connection)
	if reply.Status != nativeUncertain || reply.Reason != nativeReasonTransport {
		t.Fatal(reply)
	}
	closeNativeTest(t, server)
	listener, err := net.Listen("unix", filepath.Join(filepath.Dir(server.path), "second.sock"))
	if err != nil {
		t.Fatal(err)
	}
	defer listener.Close()
	if err := server.server.Serve(context.Background(), listener); err == nil {
		t.Fatal("server lifetime reused")
	}
}

func TestNativeServerRejectsForeignBackendResult(t *testing.T) {
	server := startNativeTestServer(t, NativeBackendFunc(func(_ context.Context, command NativeCommand) NativeReply {
		command.Token = 1
		return NativeReply{Command: command, Status: nativeRequested}
	}), time.Second, time.Second)
	command := nativeTestCommand()
	frame, _ := encodeNativeRequest(command)
	connection := dialNativeTest(t, server)
	writeNativeTest(t, connection, frame[:], true)
	reply := readNativeTest(t, connection)
	if reply.Command != command || reply.Status != nativeUncertain || reply.Reason != nativeReasonTransport {
		t.Fatal(reply)
	}
	closeNativeTest(t, server)
}

func TestNativeBridgeLaunchesExactIDAndReportsUnknownTransportOutcome(t *testing.T) {
	b, peer, reader := transportBridge(t)
	primeApps(b)
	backend := BridgeNativeBackend{Bridge: b}
	command := nativeTestCommand()
	command.Target = "yt"
	payload := make(chan map[string]any, 1)
	go func() {
		_, packet, _ := readPacket(reader)
		_, raw, _ := parsePublish(0x30, packet)
		var data map[string]any
		json.Unmarshal(raw, &data)
		payload <- data
	}()
	reply := backend.ExecuteNative(context.Background(), command)
	if reply.Command != command || reply.Status != nativeRequested || (<-payload)["appId"] != "yt" {
		t.Fatal(reply)
	}
	command.Target = "YouTube"
	if reply := backend.ExecuteNative(context.Background(), command); reply.Status != nativeRejected || reply.Reason != nativeReasonTarget {
		t.Fatal("display name became native app identity", reply)
	}
	command.Target = "yt"
	peer.Close()
	if reply := backend.ExecuteNative(context.Background(), command); reply.Status != nativeUncertain || reply.Reason != nativeReasonTransport {
		t.Fatal(reply)
	}
}
func TestNativeBridgeSourceUsesExactIDAndPreservesCECMetadata(t *testing.T) {
	for _, tc := range []struct {
		name, target, list string
		requested          bool
	}{
		{"physical", "HDMI3", `[{"sourceid":"HDMI3","sourcename":"Xbox","displayname":"XBOX","has_signal":"1","is_signal":"0","cecname":"Xbox"}]`, true},
		{"displayNameRefused", "XBOX", `[{"sourceid":"HDMI3","sourcename":"Xbox","displayname":"XBOX"}]`, false},
		{"duplicateRefused", "HDMI3", `[{"sourceid":"HDMI3"},{"sourceid":"HDMI3"}]`, false},
		{"virtual", "AnyviewCast", `[]`, true},
		{"wrongCaseRefused", "anyviewcast", `[]`, false},
	} {
		t.Run(tc.name, func(t *testing.T) {
			b, peer, reader := transportBridge(t)
			command := nativeTestCommand()
			command.Opcode, command.Target = nativeSwitchSource, tc.target
			payload := make(chan map[string]any, 1)
			go func() {
				_, _, _ = readPacket(reader)
				b.onMessage("/x/sourcelist", []byte(tc.list))
				if !tc.requested {
					payload <- nil
					return
				}
				_, packet, _ := readPacket(reader)
				_, raw, _ := parsePublish(0x30, packet)
				var data map[string]any
				json.Unmarshal(raw, &data)
				payload <- data
			}()
			reply := (BridgeNativeBackend{Bridge: b}).ExecuteNative(context.Background(), command)
			got := <-payload
			if tc.requested {
				if reply.Status != nativeRequested || got["sourceid"] != tc.target {
					t.Fatal(reply, got)
				}
				if tc.name == "physical" {
					want := map[string]any{"sourceid": "HDMI3", "sourcename": "Xbox", "displayname": "XBOX", "has_signal": "1", "is_signal": "0", "cecname": "Xbox"}
					if !reflect.DeepEqual(got, want) {
						t.Fatal(got)
					}
				}
			} else if reply.Status != nativeRejected || reply.Reason != nativeReasonTarget {
				t.Fatal(reply)
			}
			peer.SetReadDeadline(time.Now().Add(20 * time.Millisecond))
			if _, _, err := readPacket(reader); err == nil {
				t.Fatal("unexpected extra native dispatch")
			}
		})
	}
}
func TestNativeBridgeUnsupportedMenusAndDisconnectedDoNotGuessOperations(t *testing.T) {
	command := nativeTestCommand()
	backend := BridgeNativeBackend{}
	for _, opcode := range []byte{nativeStockSettings, nativeStockHome} {
		command.Opcode, command.Target = opcode, ""
		reply := backend.ExecuteNative(context.Background(), command)
		if reply.Status != nativeUnavailable || reply.Reason != nativeReasonUnsupported {
			t.Fatal(reply)
		}
	}
	command.Opcode, command.Target = nativeLaunchApp, "yt"
	if reply := backend.ExecuteNative(context.Background(), command); reply.Status != nativeUnavailable || reply.Reason != nativeReasonTransport {
		t.Fatal(reply)
	}
	b, _, _ := transportBridge(t)
	primeApps(b)
	ctx, cancel := context.WithCancel(context.Background())
	cancel()
	if reply := (BridgeNativeBackend{Bridge: b}).ExecuteNative(ctx, command); reply.Status != nativeUnavailable {
		t.Fatal(reply)
	}
}

func TestNativeBridgeCancellationDuringAppDiscoveryCannotPublishLateLaunch(t *testing.T) {
	b, peer, reader := transportBridge(t)
	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	command := nativeTestCommand()
	command.Target = "yt"
	result := make(chan NativeReply, 1)
	go func() { result <- (BridgeNativeBackend{Bridge: b}).ExecuteNative(ctx, command) }()
	if _, _, err := readPacket(reader); err != nil {
		t.Fatal(err)
	}
	cancel()
	b.onMessage("/x/applist", []byte(`[{"appId":"yt","name":"YouTube"}]`))
	if reply := <-result; reply.Status != nativeUnavailable || reply.Reason != nativeReasonTransport {
		t.Fatal(reply)
	}
	peer.SetReadDeadline(time.Now().Add(20 * time.Millisecond))
	if _, _, err := readPacket(reader); err == nil {
		t.Fatal("cancelled discovery dispatched a launch")
	}
}
