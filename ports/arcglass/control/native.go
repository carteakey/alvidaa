package main

// Experimental ArcGlass-owned IPC only. These frames are not a vendor
// protocol, focus/key acknowledgments, or evidence of a visible app transition.
// Normal startup creates no listener; explicit finite native-dir/UID/PID options
// opt in to a private endpoint backed by the existing paired session.

import (
	"context"
	"encoding/binary"
	"errors"
	"fmt"
	"io"
	"net"
	"sync"
	"time"
)

const nativeFrameBytes = 128

const (
	nativeLaunchApp byte = 1 + iota
	nativeSwitchSource
	nativeStockSettings
	nativeStockHome
)
const (
	nativeRequested byte = iota
	nativeUnavailable
	nativeRejected
	nativeFailed
	nativeUncertain
)
const (
	nativeReasonNone byte = iota
	nativeReasonUnsupported
	nativeReasonTarget
	nativeReasonTransport
	nativeReasonDeadline
)

type NativeCommand struct {
	Opcode                 byte
	Token, Epoch, Revision uint64
	Target                 string
}
type NativeReply struct {
	Command        NativeCommand
	Status, Reason byte
}

func validNativeCommand(command NativeCommand) bool {
	if command.Token == 0 || command.Epoch == 0 || command.Revision == 0 || len(command.Target) > 95 {
		return false
	}
	switch command.Opcode {
	case nativeLaunchApp, nativeSwitchSource:
		if command.Target == "" {
			return false
		}
	case nativeStockSettings, nativeStockHome:
		if command.Target != "" {
			return false
		}
	default:
		return false
	}
	for _, c := range []byte(command.Target) {
		if !(c >= 'A' && c <= 'Z' || c >= 'a' && c <= 'z' || c >= '0' && c <= '9' || c == '_' || c == '.' || c == ':' || c == '-') {
			return false
		}
	}
	return true
}
func validNativeResult(status, reason byte) bool {
	switch status {
	case nativeRequested:
		return reason == nativeReasonNone
	case nativeUnavailable:
		return reason == nativeReasonUnsupported || reason == nativeReasonTransport
	case nativeRejected:
		return reason == nativeReasonTarget
	case nativeFailed:
		return reason == nativeReasonTransport
	case nativeUncertain:
		return reason == nativeReasonTransport || reason == nativeReasonDeadline
	default:
		return false
	}
}
func nativeFrame(command NativeCommand, magic string) ([nativeFrameBytes]byte, error) {
	var frame [nativeFrameBytes]byte
	if !validNativeCommand(command) {
		return frame, errors.New("invalid native control command")
	}
	copy(frame[:4], magic)
	frame[4] = command.Opcode
	binary.BigEndian.PutUint64(frame[8:16], command.Token)
	binary.BigEndian.PutUint64(frame[16:24], command.Epoch)
	binary.BigEndian.PutUint64(frame[24:32], command.Revision)
	copy(frame[32:], command.Target)
	return frame, nil
}
func encodeNativeRequest(command NativeCommand) ([nativeFrameBytes]byte, error) {
	return nativeFrame(command, "AGC1")
}
func encodeNativeReply(reply NativeReply) ([nativeFrameBytes]byte, error) {
	var empty [nativeFrameBytes]byte
	if !validNativeResult(reply.Status, reply.Reason) {
		return empty, errors.New("invalid native control result")
	}
	frame, err := nativeFrame(reply.Command, "AGR1")
	if err != nil {
		return empty, err
	}
	frame[5], frame[6] = reply.Status, reply.Reason
	return frame, nil
}
func decodeNativeFrame(frame []byte, magic string) (NativeCommand, error) {
	var empty NativeCommand
	if len(frame) != nativeFrameBytes || string(frame[:4]) != magic || frame[7] != 0 {
		return empty, errors.New("invalid native control frame")
	}
	end := 32
	for end < len(frame) && frame[end] != 0 {
		end++
	}
	if end == len(frame) {
		return empty, errors.New("unterminated native target")
	}
	for _, c := range frame[end:] {
		if c != 0 {
			return empty, errors.New("nonzero native target padding")
		}
	}
	command := NativeCommand{Opcode: frame[4], Token: binary.BigEndian.Uint64(frame[8:16]),
		Epoch: binary.BigEndian.Uint64(frame[16:24]), Revision: binary.BigEndian.Uint64(frame[24:32]), Target: string(frame[32:end])}
	if !validNativeCommand(command) {
		return empty, errors.New("invalid native command fields")
	}
	return command, nil
}
func decodeNativeRequest(frame []byte) (NativeCommand, error) {
	if len(frame) != nativeFrameBytes || frame[5] != 0 || frame[6] != 0 {
		return NativeCommand{}, errors.New("invalid native request reserved bytes")
	}
	return decodeNativeFrame(frame, "AGC1")
}
func decodeNativeReply(frame []byte) (NativeReply, error) {
	var empty NativeReply
	command, err := decodeNativeFrame(frame, "AGR1")
	if err != nil {
		return empty, err
	}
	if !validNativeResult(frame[5], frame[6]) {
		return empty, errors.New("invalid native reply status/reason")
	}
	return NativeReply{Command: command, Status: frame[5], Reason: frame[6]}, nil
}

// A backend receives an immutable value and should honor cancellation before
// dispatch where possible. Cancellation/timeout never proves that an operation
// already dispatched was reversed. The server keeps its one busy slot until
// ExecuteNative actually returns; an uncooperative backend cannot accumulate
// repeated abandoned goroutines. Caller must bound backend lifetime separately.
type NativeBackend interface {
	ExecuteNative(context.Context, NativeCommand) NativeReply
}
type NativeBackendFunc func(context.Context, NativeCommand) NativeReply

func (f NativeBackendFunc) ExecuteNative(ctx context.Context, command NativeCommand) NativeReply {
	return f(ctx, command)
}

type NativeServer struct {
	backend                       NativeBackend
	readTimeout, operationTimeout time.Duration
	writeTimeout                  time.Duration
	mu                            sync.Mutex
	started                       bool
	connections                   map[net.Conn]struct{}
	busy                          chan struct{}
	wg                            sync.WaitGroup
	drained                       chan struct{}
	startedSignal                 chan struct{}
}

// This constructor creates no socket, file, credential or worker. Serve borrows
// a caller-created listener whose local path ownership, permissions and peer
// admission have already been validated externally. TCP/LAN exposure is not an
// acceptable production adapter. The listener is closed on Serve termination.
// Only one Serve call is allowed per server lifetime, even after failure.
func NewNativeServer(backend NativeBackend, readTimeout, operationTimeout, writeTimeout time.Duration) (*NativeServer, error) {
	if backend == nil || readTimeout <= 0 || readTimeout > 5*time.Second || operationTimeout <= 0 ||
		operationTimeout > 15*time.Second || writeTimeout <= 0 || writeTimeout > 5*time.Second {
		return nil, errors.New("bounded native backend and timeouts required")
	}
	return &NativeServer{backend: backend, readTimeout: readTimeout, operationTimeout: operationTimeout,
		writeTimeout: writeTimeout, connections: make(map[net.Conn]struct{}), busy: make(chan struct{}, 1), drained: make(chan struct{}), startedSignal: make(chan struct{})}, nil
}

// Started closes after Serve owns its lifetime. It is not backend readiness,
// foreground/focus proof or permission to dispatch a command.
func (server *NativeServer) Started() <-chan struct{} { return server.startedSignal }
func (server *NativeServer) closeConnections() {
	server.mu.Lock()
	connections := make([]net.Conn, 0, len(server.connections))
	for connection := range server.connections {
		connections = append(connections, connection)
	}
	server.mu.Unlock()
	for _, connection := range connections {
		connection.Close()
	}
}
func nativeCleanupError(err error) error {
	if err == nil {
		return nil
	}
	if multiple, ok := err.(interface{ Unwrap() []error }); ok {
		var retained []error
		for _, child := range multiple.Unwrap() {
			if remaining := nativeCleanupError(child); remaining != nil {
				retained = append(retained, remaining)
			}
		}
		return errors.Join(retained...)
	}
	if wrapped, ok := err.(interface{ Unwrap() error }); ok {
		if child := wrapped.Unwrap(); child != nil && nativeCleanupError(child) == nil {
			return nil
		}
		return err
	}
	if errors.Is(err, net.ErrClosed) {
		return nil
	}
	return err
}
func (server *NativeServer) Serve(ctx context.Context, listener net.Listener) (serveErr error) {
	if ctx == nil || listener == nil {
		return errors.New("native listener and context required")
	}
	server.mu.Lock()
	if server.started {
		server.mu.Unlock()
		return errors.New("native server lifetime already used")
	}
	server.started = true
	close(server.startedSignal)
	server.mu.Unlock()
	stopped := make(chan struct{})
	defer func() {
		close(stopped)
		if err := nativeCleanupError(listener.Close()); err != nil {
			// A private endpoint may intentionally preserve an altered pathname.
			// Do not report clean shutdown when that cleanup could not be proved.
			serveErr = errors.Join(serveErr, err)
		}
		server.closeConnections()
		go func() { server.wg.Wait(); close(server.drained) }()
	}()
	go func() {
		select {
		case <-ctx.Done():
			listener.Close()
			server.closeConnections()
		case <-stopped:
		}
	}()
	for {
		connection, err := listener.Accept()
		if err != nil {
			if ctx.Err() != nil {
				return nil
			}
			return err
		}
		if ctx.Err() != nil {
			connection.Close()
			continue
		}
		select {
		case server.busy <- struct{}{}:
			server.mu.Lock()
			server.connections[connection] = struct{}{}
			server.mu.Unlock()
			server.wg.Add(1)
			go server.handle(ctx, connection)
		default:
			connection.Close() // No parsing/dispatch or speculative reply when busy.
		}
	}
}

// Drain requires Serve to terminate first; cancellation closes connections but
// is not a backend-drain proof. If this returns a deadline, keep dependencies
// alive or terminate the owned process; never assume callbacks were revoked.
func (server *NativeServer) Drain(ctx context.Context) error {
	if ctx == nil {
		return errors.New("native drain context required")
	}
	server.mu.Lock()
	started := server.started
	server.mu.Unlock()
	if !started {
		return errors.New("native server has not served")
	}
	select {
	case <-server.drained:
		return nil
	case <-ctx.Done():
		return ctx.Err()
	}
}
func (server *NativeServer) handle(ctx context.Context, connection net.Conn) {
	defer server.wg.Done()
	defer func() {
		connection.Close()
		server.mu.Lock()
		delete(server.connections, connection)
		server.mu.Unlock()
	}()
	backendOwnsSlot := false
	defer func() {
		if !backendOwnsSlot {
			<-server.busy
		}
	}()
	if connection.SetReadDeadline(time.Now().Add(server.readTimeout)) != nil {
		return
	}
	var frame [nativeFrameBytes]byte
	if _, err := io.ReadFull(connection, frame[:]); err != nil {
		return
	}
	// One request and FIN only. A client must shutdown its write half; trailing
	// frames/bytes and an unclosed stream never execute a backend operation.
	var extra [1]byte
	if n, err := connection.Read(extra[:]); n != 0 || err != io.EOF {
		return
	}
	command, err := decodeNativeRequest(frame[:])
	if err != nil || ctx.Err() != nil {
		return
	}
	operation, cancel := context.WithTimeout(ctx, server.operationTimeout)
	defer cancel()
	result := make(chan NativeReply, 1)
	handlerDone := make(chan struct{})
	defer close(handlerDone)
	server.wg.Add(1)
	backendOwnsSlot = true
	go func() {
		defer server.wg.Done()
		defer func() { <-handlerDone; <-server.busy }()
		result <- server.backend.ExecuteNative(operation, command)
	}()
	reply := NativeReply{Command: command, Status: nativeUncertain, Reason: nativeReasonDeadline}
	select {
	case backendReply := <-result:
		if operation.Err() != nil {
			if errors.Is(operation.Err(), context.Canceled) {
				reply.Reason = nativeReasonTransport
			}
		} else if backendReply.Command == command && validNativeResult(backendReply.Status, backendReply.Reason) {
			reply.Status, reply.Reason = backendReply.Status, backendReply.Reason
		} else {
			reply.Reason = nativeReasonTransport
		}
	case <-operation.Done():
		if errors.Is(operation.Err(), context.Canceled) {
			reply.Reason = nativeReasonTransport
		}
	}
	response, err := encodeNativeReply(reply)
	if err != nil || connection.SetWriteDeadline(time.Now().Add(server.writeTimeout)) != nil {
		return
	}
	for written := 0; written < len(response); {
		n, err := connection.Write(response[written:])
		if err != nil || n <= 0 {
			return
		}
		written += n
	}
}

// BridgeNativeBackend uses only existing paired app/source operations. It has
// no extra MQTT identity, generic key/URL route, settings setter or native-host
// binding. REQUESTED means publish completed, never actual playback or focus.
// Existing Bridge catalogue/transport calls have their own waits; cancellation
// does not forcibly interrupt them and may leave the operation outcome unknown.
type BridgeNativeBackend struct{ Bridge *Bridge }

func (backend BridgeNativeBackend) ExecuteNative(ctx context.Context, command NativeCommand) NativeReply {
	reply := NativeReply{Command: command, Status: nativeUnavailable, Reason: nativeReasonTransport}
	if !validNativeCommand(command) {
		reply.Status, reply.Reason = nativeRejected, nativeReasonTarget
		return reply
	}
	if command.Opcode == nativeStockSettings || command.Opcode == nativeStockHome {
		reply.Reason = nativeReasonUnsupported
		return reply
	}
	b := backend.Bridge
	if ctx == nil || ctx.Err() != nil || b == nil || b.mc == nil || !b.mc.Connected() {
		return reply
	}
	if command.Opcode == nativeLaunchApp {
		// Resolve an exact installed identity before dispatch. launchApp's legacy
		// helper can wait for discovery and dispatch after cancellation, so the
		// native lane uses the same payload/intent policy with fresh checks.
		var selected map[string]any
		matches := 0
		for _, app := range b.appsList() {
			if fmt.Sprint(app["appId"]) == command.Target {
				selected = app
				matches++
			}
		}
		if ctx.Err() != nil || !b.mc.Connected() {
			return reply
		}
		if matches != 1 {
			reply.Status, reply.Reason = nativeRejected, nativeReasonTarget
			return reply
		}
		b.hub.Broadcast(map[string]any{"t": "intent", "kind": "launch", "appId": selected["appId"]})
		// Broadcast can wait on existing observers. Recheck immediately before
		// publishing; cancellation cannot reverse a publish already in progress.
		if ctx.Err() != nil || !b.mc.Connected() {
			b.hub.Broadcast(map[string]any{"t": "intent-result", "kind": "launch", "appId": selected["appId"], "ok": false})
			return reply
		}
		if err := b.call("ui_service", "launchapp", appPayload(selected)); err != nil {
			b.hub.Broadcast(map[string]any{"t": "intent-result", "kind": "launch", "appId": selected["appId"], "ok": false})
			reply.Status, reply.Reason = nativeUncertain, nativeReasonTransport
			return reply
		}
		reply.Status, reply.Reason = nativeRequested, nativeReasonNone
		return reply
	}
	var selected map[string]any
	matches := 0
	for _, source := range b.sourcesList() {
		if fmt.Sprint(source["sourceid"]) == command.Target {
			selected = source
			matches++
		}
	}
	if matches == 0 {
		if name, ok := virtualSources[command.Target]; ok {
			selected = map[string]any{"sourceid": command.Target, "sourcename": name, "displayname": name}
			matches = 1
		}
	}
	if matches != 1 {
		reply.Status, reply.Reason = nativeRejected, nativeReasonTarget
		return reply
	}
	if ctx.Err() != nil || !b.mc.Connected() {
		return reply // Discovery timed out/cancelled before any switch dispatch.
	}
	b.hub.Broadcast(map[string]any{"t": "intent", "kind": "source", "sourceId": selected["sourceid"]})
	if ctx.Err() != nil || !b.mc.Connected() {
		b.hub.Broadcast(map[string]any{"t": "intent-result", "kind": "source", "ok": false})
		return reply
	}
	if err := b.call("ui_service", "changesource", selected); err != nil {
		b.hub.Broadcast(map[string]any{"t": "intent-result", "kind": "source", "ok": false})
		reply.Status, reply.Reason = nativeUncertain, nativeReasonTransport
		return reply
	}
	reply.Status, reply.Reason = nativeRequested, nativeReasonNone
	return reply
}
