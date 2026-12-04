package main

import (
	"crypto/tls"
	"errors"
	"net"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"syscall"
)

type controlCredentials struct {
	root, path string
	tls        *tls.Config
	store      *privateCredentialStore
	lock       *os.File
}

func validatePrivateBroker(address string) error {
	host, port, err := net.SplitHostPort(address)
	ip := net.ParseIP(host)
	number, e := strconv.Atoi(port)
	if err != nil || ip == nil || !ip.IsLoopback() || e != nil || number < 1 || number > 65535 {
		return errors.New("private credential mode requires a numeric loopback broker")
	}
	return nil
}

// No broker or listener is started here. Keep this lease alive until every
// service/bridge worker has joined; strict mode never takes a second lock.
func acquireControlCredentials(directory, assets string, strict bool) (*controlCredentials, error) {
	if directory == "" {
		return nil, errors.New("explicit private keys directory required")
	}
	if strict {
		var roots []string
		if assets != "" {
			roots = []string{assets}
		}
		store, _, config, err := openPrivateCredentialStore(directory, roots)
		if err != nil {
			return nil, err
		}
		return &controlCredentials{root: directory, path: filepath.Join(directory, "tokens.json"), tls: config, store: store}, nil
	}
	root, err := filepath.EvalSymlinks(directory)
	if err != nil {
		return nil, err
	}
	root, err = filepath.Abs(root)
	if err != nil {
		return nil, err
	}
	if assets != "" {
		assetRoot, e := filepath.EvalSymlinks(assets)
		if e != nil {
			return nil, e
		}
		assetRoot, e = filepath.Abs(assetRoot)
		if e != nil {
			return nil, e
		}
		if root == assetRoot || strings.HasPrefix(root, strings.TrimRight(assetRoot, string(os.PathSeparator))+string(os.PathSeparator)) {
			return nil, errors.New("credentials must be outside HTTP assets")
		}
	}
	path := filepath.Join(root, "tokens.json")
	tokens := loadTokens(path)
	if tokens == nil || str(tokens, "_username") == "" || str(tokens, "accesstoken") == "" {
		return nil, errors.New("paired session required; no legacy-auth fallback")
	}
	info, err := os.Stat(path)
	if err != nil {
		return nil, err
	}
	if info.Mode().Perm()&0077 != 0 {
		return nil, errors.New("token file must be owner-only")
	}
	config, err := tlsConfig(root)
	if err != nil {
		return nil, errors.New("client certificate unavailable")
	}
	lock, err := os.OpenFile(filepath.Join(root, "control.lock"), os.O_CREATE|os.O_RDWR, 0600)
	if err != nil {
		return nil, err
	}
	if err = syscall.Flock(int(lock.Fd()), syscall.LOCK_EX|syscall.LOCK_NB); err != nil {
		lock.Close()
		return nil, errors.New("another local control process owns these credentials")
	}
	return &controlCredentials{root: root, path: path, tls: config, lock: lock}, nil
}

func (c *controlCredentials) Close() error {
	if c.store != nil {
		return c.store.Close()
	}
	if c.lock != nil {
		return c.lock.Close()
	}
	return nil
}
