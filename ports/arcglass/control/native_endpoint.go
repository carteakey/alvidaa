package main

// Private ArcGlass-owned Unix listener. Normal startup leaves it disabled; an
// explicit finite native-dir/UID/PID option can construct it. The endpoint
// grants no TV AppManager, input/focus, credential or startup authority.
import (
	"errors"
	"fmt"
	"net"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"sync/atomic"
	"syscall"
)

type NativePeerPolicy struct {
	UID uint32
	// PID0 accepts any positive kernel PID with the exact UID. A separately
	// supervised client may be pinned to its positive PID. Neither proves
	// executable identity or protects against a privileged/same-UID attacker.
	PID int
}

type nativeFileIdentity struct {
	dev, ino uint64
	uid      uint32
}

func nativeIdentity(info os.FileInfo) (nativeFileIdentity, error) {
	stat, ok := info.Sys().(*syscall.Stat_t)
	if !ok {
		return nativeFileIdentity{}, errors.New("native filesystem identity unavailable")
	}
	return nativeFileIdentity{uint64(stat.Dev), uint64(stat.Ino), stat.Uid}, nil
}
func nativeDirectoryInfo(directory string) (os.FileInfo, error) {
	if !filepath.IsAbs(directory) || filepath.Clean(directory) != directory || directory == string(os.PathSeparator) {
		return nil, errors.New("native endpoint requires an absolute canonical private directory")
	}
	// Validate all components, not only a symlink-free last component. Writable
	// sticky root/euid-owned temporary ancestors are permitted. The final owned
	// namespace must be reserved for cooperating ArcGlass processes.
	current := string(os.PathSeparator)
	var last os.FileInfo
	for _, component := range strings.Split(strings.TrimPrefix(directory, current), string(os.PathSeparator)) {
		if component == "" {
			return nil, errors.New("invalid native directory component")
		}
		current = filepath.Join(current, component)
		info, err := os.Lstat(current)
		if err != nil {
			return nil, err
		}
		if !info.IsDir() || info.Mode()&os.ModeSymlink != 0 {
			return nil, errors.New("native directory component is not a real directory")
		}
		identity, err := nativeIdentity(info)
		if err != nil {
			return nil, err
		}
		if identity.uid != 0 && identity.uid != uint32(os.Geteuid()) {
			return nil, errors.New("native directory ancestor ownership refused")
		}
		if info.Mode().Perm()&0022 != 0 && info.Mode()&os.ModeSticky == 0 {
			return nil, errors.New("native directory ancestor is writable without sticky protection")
		}
		last = info
	}
	identity, err := nativeIdentity(last)
	if err != nil {
		return nil, err
	}
	if identity.uid != uint32(os.Geteuid()) || last.Mode().Perm() != 0700 || last.Mode()&(os.ModeSetuid|os.ModeSetgid|os.ModeSticky) != 0 {
		return nil, errors.New("native endpoint directory must be euid-owned mode0700")
	}
	return last, nil
}

type NativePrivateEndpoint struct {
	listener                          *net.UnixListener
	directory                         *os.File
	directoryPath, socketPath         string
	directoryIdentity, socketIdentity nativeFileIdentity
	policy                            NativePeerPolicy
	mu                                sync.Mutex
	closed                            bool
	closeErr                          error
	rejected                          atomic.Uint64
}

// NewNativePrivateEndpoint creates only control.sock in an existing private
// euid-owned0700 directory, without changing umask or removing any existing
// entry. Callers must reserve the namespace for cooperating ArcGlass processes.
// Before/after identity checks detect replacement, but pathname bind/unlink is
// not atomic against a hostile concurrent actor with the same UID/root. The
// listener never uses Go's automatic unlink-on-close: replacements are retained.
// Production callers still need finite lease/supervision and independent recovery.
func NewNativePrivateEndpoint(directory string, policy NativePeerPolicy) (*NativePrivateEndpoint, error) {
	if policy.PID < 0 {
		return nil, errors.New("native peer PID must be zero or positive")
	}
	info, err := nativeDirectoryInfo(directory)
	if err != nil {
		return nil, err
	}
	dirIdentity, err := nativeIdentity(info)
	if err != nil {
		return nil, err
	}
	path := filepath.Join(directory, "control.sock")
	if len(path) > 103 {
		return nil, errors.New("native Unix socket pathname too long")
	}
	parent, err := os.OpenFile(directory, os.O_RDONLY|syscall.O_DIRECTORY|syscall.O_NOFOLLOW|syscall.O_CLOEXEC, 0)
	if err != nil {
		return nil, err
	}
	keepParent := false
	defer func() {
		if !keepParent {
			parent.Close()
		}
	}()
	pinned, err := parent.Stat()
	if err != nil {
		return nil, err
	}
	pinnedIdentity, err := nativeIdentity(pinned)
	if err != nil || pinnedIdentity != dirIdentity {
		return nil, errors.New("native endpoint directory changed while opening")
	}
	if _, err = os.Lstat(path); !errors.Is(err, os.ErrNotExist) {
		return nil, errors.New("native endpoint refuses an existing or inaccessible socket entry")
	}
	again, err := nativeDirectoryInfo(directory)
	if err != nil {
		return nil, err
	}
	againIdentity, err := nativeIdentity(again)
	if err != nil || againIdentity != dirIdentity {
		return nil, errors.New("native endpoint directory changed before bind")
	}
	listener, err := net.ListenUnix("unix", &net.UnixAddr{Name: path, Net: "unix"})
	if err != nil {
		return nil, err
	}
	listener.SetUnlinkOnClose(false)
	keepListener := false
	defer func() {
		if !keepListener {
			listener.Close()
		}
	}()
	entry, err := os.Lstat(path)
	if err != nil {
		return nil, fmt.Errorf("native bound socket identity unavailable: %w", err)
	}
	socketIdentity, err := nativeIdentity(entry)
	if err != nil || entry.Mode()&os.ModeSocket == 0 || socketIdentity.uid != uint32(os.Geteuid()) {
		return nil, errors.New("native bound entry is not an owned Unix socket; retained")
	}
	endpoint := &NativePrivateEndpoint{listener: listener, directory: parent, directoryPath: directory, socketPath: path,
		directoryIdentity: dirIdentity, socketIdentity: socketIdentity, policy: policy}
	// Record before chmod and validate again afterward. Constructor cleanup also
	// checks these identities; it never removes an unknown replacement.
	if err = endpoint.sameDirectory(); err != nil {
		return nil, err
	}
	if err = endpoint.socketInfo(false); err != nil {
		return nil, err
	}
	if err = os.Chmod(path, 0600); err != nil {
		_ = endpoint.cleanupSocket(false)
		return nil, err
	}
	if err = endpoint.current(); err != nil {
		_ = endpoint.cleanupSocket(false)
		return nil, err
	}
	keepParent, keepListener = true, true
	return endpoint, nil
}
func (endpoint *NativePrivateEndpoint) sameDirectory() error {
	info, err := nativeDirectoryInfo(endpoint.directoryPath)
	if err != nil {
		return err
	}
	identity, err := nativeIdentity(info)
	if err != nil || identity != endpoint.directoryIdentity {
		return errors.New("native endpoint parent identity changed; namespace retained")
	}
	pinned, err := endpoint.directory.Stat()
	if err != nil {
		return err
	}
	pinnedIdentity, err := nativeIdentity(pinned)
	if err != nil || pinnedIdentity != endpoint.directoryIdentity || pinned.Mode().Perm() != 0700 {
		return errors.New("native endpoint pinned directory changed")
	}
	return nil
}
func (endpoint *NativePrivateEndpoint) socketInfo(checkMode bool) error {
	info, err := os.Lstat(endpoint.socketPath)
	if err != nil {
		return err
	}
	identity, err := nativeIdentity(info)
	if err != nil || identity != endpoint.socketIdentity || info.Mode()&os.ModeSocket == 0 ||
		(checkMode && info.Mode().Perm() != 0600) {
		return errors.New("native socket identity/mode changed; entry retained")
	}
	return nil
}
func (endpoint *NativePrivateEndpoint) current() error {
	if err := endpoint.sameDirectory(); err != nil {
		return err
	}
	return endpoint.socketInfo(true)
}
func (endpoint *NativePrivateEndpoint) cleanupSocket(checkMode bool) error {
	if err := endpoint.sameDirectory(); err != nil {
		return err
	}
	if err := endpoint.socketInfo(checkMode); err != nil {
		return err
	}
	return os.Remove(endpoint.socketPath)
}
func (endpoint *NativePrivateEndpoint) Accept() (net.Conn, error) {
	for {
		endpoint.mu.Lock()
		if endpoint.closed {
			endpoint.mu.Unlock()
			return nil, net.ErrClosed
		}
		pathErr := endpoint.current()
		endpoint.mu.Unlock()
		if pathErr != nil {
			return nil, pathErr
		}
		connection, err := endpoint.listener.AcceptUnix()
		if err != nil {
			return nil, err
		}
		uid, pid, peerErr := nativeUnixPeer(connection)
		endpoint.mu.Lock()
		if endpoint.closed {
			pathErr = net.ErrClosed
		} else {
			pathErr = endpoint.current()
		}
		endpoint.mu.Unlock()
		if pathErr != nil {
			connection.Close()
			return nil, pathErr
		}
		if peerErr != nil || uid != endpoint.policy.UID || pid <= 0 || (endpoint.policy.PID > 0 && pid != endpoint.policy.PID) {
			connection.Close()
			endpoint.rejected.Add(1)
			// Admission failure is not listener failure. Block for the next peer
			// rather than terminating the service or polling/sleeping. The outer
			// lease/Close cancels this Accept even if every peer is refused.
			continue
		}
		return connection, nil
	}
}
func (endpoint *NativePrivateEndpoint) Addr() net.Addr   { return endpoint.listener.Addr() }
func (endpoint *NativePrivateEndpoint) Path() string     { return endpoint.socketPath }
func (endpoint *NativePrivateEndpoint) Rejected() uint64 { return endpoint.rejected.Load() }
func (endpoint *NativePrivateEndpoint) Close() error {
	endpoint.mu.Lock()
	defer endpoint.mu.Unlock()
	if endpoint.closed {
		return endpoint.closeErr
	}
	endpoint.closed = true
	closeErr := endpoint.listener.Close()
	cleanupErr := endpoint.cleanupSocket(true)
	fdErr := endpoint.directory.Close()
	endpoint.closeErr = errors.Join(closeErr, cleanupErr, fdErr)
	return endpoint.closeErr
}
