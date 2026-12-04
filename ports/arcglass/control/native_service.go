package main

// Explicit opt-in for the existing finite TV-local control process. Shares its
// backend/session; adds neither pairing nor a second MQTT connection. It has no
// startup, default-Home, input remapping, registration or focus authority.
import (
	"context"
	"errors"
	"fmt"
	"math"
	"strings"
	"time"
)

type nativeServiceOptions struct {
	Directory string
	UID       int64
	PID       int
}

// Narrow finite-trial policy: no source switching, stock menus or other apps.
// The normal endpoint/backend remains unchanged when this option is absent.
func restrictNativeApp(next NativeBackend, id string) NativeBackend {
	return restrictNativeApps(next, []string{id})
}

func nativeTrialApps(directory, single, multiple string) ([]string, error) {
	if single == "" && multiple == "" {
		return nil, nil
	}
	if directory == "" || single != "" && multiple != "" {
		return nil, errors.New("native app restriction requires one explicit policy and a native endpoint")
	}
	ids := []string{single}
	if multiple != "" {
		ids = strings.Split(multiple, ",")
	}
	if len(ids) < 1 || len(ids) > 6 {
		return nil, errors.New("native trial permits one to six exact app IDs")
	}
	seen := make(map[string]bool)
	for _, id := range ids {
		if seen[id] || !validNativeCommand(NativeCommand{Opcode: nativeLaunchApp, Token: 1, Epoch: 1, Revision: 1, Target: id}) {
			return nil, errors.New("native trial app ID is invalid or duplicated")
		}
		seen[id] = true
	}
	return ids, nil
}

func restrictNativeApps(next NativeBackend, ids []string) NativeBackend {
	allowed := make(map[string]bool, len(ids))
	for _, id := range ids {
		allowed[id] = true
	}
	return NativeBackendFunc(func(ctx context.Context, c NativeCommand) NativeReply {
		if c.Opcode != nativeLaunchApp || !allowed[c.Target] {
			return NativeReply{Command: c, Status: nativeUnavailable, Reason: nativeReasonUnsupported}
		}
		return next.ExecuteNative(ctx, c)
	})
}

func (o nativeServiceOptions) validate() error {
	if o.Directory == "" {
		if o.UID != -1 || o.PID != 0 {
			return errors.New("native peer requires explicit native directory")
		}
		return nil
	}
	if o.UID <= 0 || o.UID > math.MaxUint32 || o.PID <= 0 || int64(o.PID) > math.MaxInt32 {
		return errors.New("native endpoint requires explicit non-root UID and positive renderer PID")
	}
	return nil
}

type nativeControlService struct {
	server   *NativeServer
	cancel   context.CancelFunc
	done     chan struct{}
	serveErr error
}

func startNativeControl(ctx context.Context, backend NativeBackend, o nativeServiceOptions) (*nativeControlService, error) {
	if err := o.validate(); err != nil {
		return nil, err
	}
	if o.Directory == "" {
		return nil, nil
	}
	if ctx == nil || backend == nil {
		return nil, errors.New("native context/backend required")
	}
	deadline, bounded := ctx.Deadline()
	if !bounded || ctx.Err() != nil || time.Until(deadline) > 120*time.Second {
		return nil, errors.New("native endpoint requires a finite lease")
	}
	server, err := NewNativeServer(backend, 800*time.Millisecond, 2*time.Second, 800*time.Millisecond)
	if err != nil {
		return nil, err
	}
	endpoint, err := NewNativePrivateEndpoint(o.Directory, NativePeerPolicy{UID: uint32(o.UID), PID: o.PID})
	if err != nil {
		return nil, err
	}
	operation, cancel := context.WithCancel(ctx)
	s := &nativeControlService{server: server, cancel: cancel, done: make(chan struct{})}
	go func() { s.serveErr = server.Serve(operation, endpoint); close(s.done) }()
	select {
	case <-server.Started():
	case <-ctx.Done():
		cancel()
	}
	return s, nil
}
func (s *nativeControlService) closeAndDrain(ctx context.Context) error {
	if s == nil {
		return nil
	}
	if ctx == nil {
		return errors.New("native shutdown deadline required")
	}
	s.cancel()
	select {
	case <-s.done:
	case <-ctx.Done():
		return fmt.Errorf("native server stop unconfirmed: %w", ctx.Err())
	}
	return errors.Join(s.serveErr, s.server.Drain(ctx))
}
