package main

// Credential storage for a future supervised TV-local installation. The trial
// entry point does not enable this store or provision a production namespace.
// Directory identity checks assume cooperating same-UID/root processes; they
// do not claim exclusion against a hostile actor with those privileges.
import (
	"crypto/sha256"
	"crypto/tls"
	"encoding/json"
	"errors"
	"io"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"syscall"
)

const credentialLimit = 65536

type privateCredentialStore struct {
	mu                     sync.Mutex
	directory              string
	parent, lock           *os.File
	dirID, tokenID, lockID nativeFileIdentity
	certID, keyID          nativeFileIdentity
	tokenHash              [32]byte
	certHash, keyHash      [32]byte
	clientID, username     string
	closed, uncertain      bool
	syncDirectory          func() error
	pinnedDirectory        bool
}

func privateCredentialFile(info os.FileInfo, maximum int64) (nativeFileIdentity, error) {
	id, err := nativeIdentity(info)
	stat, ok := info.Sys().(*syscall.Stat_t)
	if err != nil || !ok || !info.Mode().IsRegular() || info.Mode().Perm() != 0600 || info.Mode()&(os.ModeSetuid|os.ModeSetgid|os.ModeSticky) != 0 || id.uid != uint32(os.Geteuid()) || stat.Nlink != 1 || info.Size() < 0 || info.Size() > maximum {
		return nativeFileIdentity{}, errors.New("private credential file metadata refused")
	}
	return id, nil
}

func (s *privateCredentialStore) checkDirectory() error {
	var info os.FileInfo
	var err error
	if s.pinnedDirectory {
		info, err = s.parent.Stat()
		if err == nil && (!info.IsDir() || info.Mode().Perm() != 0700 || info.Mode()&(os.ModeSticky|os.ModeSetuid|os.ModeSetgid) != 0) {
			return errors.New("private directory access changed")
		}
	} else {
		info, err = nativeDirectoryInfo(s.directory)
	}
	if err != nil {
		return errors.New("private credential namespace unavailable")
	}
	id, err := nativeIdentity(info)
	pinned, pinErr := s.parent.Stat()
	if err != nil || pinErr != nil {
		return errors.New("private credential namespace changed")
	}
	pinID, err := nativeIdentity(pinned)
	if err != nil || id != s.dirID || pinID != s.dirID {
		return errors.New("private credential namespace changed")
	}
	if s.lock != nil {
		pinned, e := s.lock.Stat()
		if e != nil {
			return errors.New("private credential lock descriptor unavailable")
		}
		pinnedID, e := privateCredentialFile(pinned, 0)
		if e != nil || pinnedID != s.lockID {
			return errors.New("private credential lock descriptor changed")
		}
		entry, e := os.Lstat(filepath.Join(s.directory, "control.lock"))
		if e != nil {
			return errors.New("private credential lock changed")
		}
		current, e := privateCredentialFile(entry, 0)
		if e != nil || current != s.lockID {
			return errors.New("private credential lock changed")
		}
	}
	return nil
}

// Snapshot revalidates the pinned namespace, lock and committed token snapshot
// for every strict startup/reconnect. It returns a fresh map to each caller.
func (s *privateCredentialStore) Snapshot() (Tokens, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed || s.uncertain {
		return nil, errors.New("private credentials unavailable pending reconciliation")
	}
	if err := s.checkCertificateFiles(); err != nil {
		return nil, err
	}
	raw, id, err := s.read("tokens.json")
	if err != nil {
		return nil, err
	}
	if id != s.tokenID || sha256.Sum256(raw) != s.tokenHash {
		return nil, errors.New("private token snapshot changed outside this store")
	}
	var tokens Tokens
	if json.Unmarshal(raw, &tokens) != nil || str(tokens, "_client_id") != s.clientID || str(tokens, "_username") != s.username || str(tokens, "accesstoken") == "" {
		return nil, errors.New("private token snapshot invalid")
	}
	return tokens, nil
}

func (s *privateCredentialStore) checkCertificateFiles() error {
	cert, id, err := s.read("vidaa_cert.pem")
	if err != nil {
		return err
	}
	if id != s.certID || sha256.Sum256(cert) != s.certHash {
		return errors.New("private client certificate changed outside this store")
	}
	key, id, err := s.read("vidaa_key.pem")
	if err != nil {
		return err
	}
	if id != s.keyID || sha256.Sum256(key) != s.keyHash {
		return errors.New("private client key changed outside this store")
	}
	return nil
}

func (s *privateCredentialStore) read(name string) ([]byte, nativeFileIdentity, error) {
	if err := s.checkDirectory(); err != nil {
		return nil, nativeFileIdentity{}, err
	}
	path := filepath.Join(s.directory, name)
	before, err := os.Lstat(path)
	if err != nil {
		return nil, nativeFileIdentity{}, errors.New("private credential file unavailable")
	}
	id, err := privateCredentialFile(before, credentialLimit)
	if err != nil {
		return nil, nativeFileIdentity{}, err
	}
	f, err := os.OpenFile(path, os.O_RDONLY|syscall.O_NOFOLLOW|syscall.O_NONBLOCK|syscall.O_CLOEXEC, 0)
	if err != nil {
		return nil, nativeFileIdentity{}, errors.New("private credential file open refused")
	}
	defer f.Close()
	opened, err := f.Stat()
	if err != nil {
		return nil, nativeFileIdentity{}, errors.New("private credential file stat failed")
	}
	openID, err := privateCredentialFile(opened, credentialLimit)
	if err != nil || openID != id {
		return nil, nativeFileIdentity{}, errors.New("private credential file changed")
	}
	raw, err := io.ReadAll(io.LimitReader(f, credentialLimit+1))
	after, statErr := f.Stat()
	entry, entryErr := os.Lstat(path)
	if err != nil || statErr != nil || entryErr != nil || len(raw) > credentialLimit {
		return nil, nativeFileIdentity{}, errors.New("private credential read failed")
	}
	afterID, e1 := privateCredentialFile(after, credentialLimit)
	entryID, e2 := privateCredentialFile(entry, credentialLimit)
	if e1 != nil || e2 != nil || afterID != id || entryID != id || int64(len(raw)) != before.Size() || after.Size() != before.Size() || !after.ModTime().Equal(before.ModTime()) || s.checkDirectory() != nil {
		return nil, nativeFileIdentity{}, errors.New("private credential file changed while reading")
	}
	return raw, id, nil
}

// Opens only the modern three-file credential layout; it never falls back to
// legacy auth or searches the helper/development machine. The directory must
// already be provisioned, euid-owned0700 and outside each supplied HTTP asset
// root. The caller must supply every active asset root; this is not a scan of
// running servers or unknown HTTP aliases.
func openPrivateCredentialStore(directory string, assetRoots []string) (*privateCredentialStore, Tokens, *tls.Config, error) {
	for _, root := range assetRoots {
		if !filepath.IsAbs(root) || filepath.Clean(root) != root {
			return nil, nil, nil, errors.New("canonical HTTP asset roots required")
		}
		resolved, err := filepath.EvalSymlinks(root)
		if err != nil {
			return nil, nil, nil, errors.New("HTTP asset root unavailable")
		}
		if directory == resolved || strings.HasPrefix(directory, strings.TrimRight(resolved, string(os.PathSeparator))+string(os.PathSeparator)) {
			return nil, nil, nil, errors.New("credentials overlap HTTP assets")
		}
	}
	info, err := nativeDirectoryInfo(directory)
	if err != nil {
		return nil, nil, nil, errors.New("private credential directory refused")
	}
	id, err := nativeIdentity(info)
	if err != nil {
		return nil, nil, nil, err
	}
	parent, err := os.OpenFile(directory, os.O_RDONLY|syscall.O_DIRECTORY|syscall.O_NOFOLLOW|syscall.O_CLOEXEC, 0)
	if err != nil {
		return nil, nil, nil, errors.New("private credential directory open refused")
	}
	return loadPrivateStore(directory, parent, id, false)
}

// The caller passes ownership of the directory descriptor. Pinned readers use
// a process-private descriptor-relative pathname on Linux.
func loadPrivateStore(directory string, parent *os.File, id nativeFileIdentity, pinned bool) (*privateCredentialStore, Tokens, *tls.Config, error) {
	var err error
	s := &privateCredentialStore{directory: directory, parent: parent, dirID: id, syncDirectory: parent.Sync, pinnedDirectory: pinned}
	keep := false
	defer func() {
		if !keep {
			s.Close()
		}
	}()
	if err = s.checkDirectory(); err != nil {
		return nil, nil, nil, err
	}
	lockPath := filepath.Join(directory, "control.lock")
	if entry, e := os.Lstat(lockPath); e == nil {
		if _, e = privateCredentialFile(entry, 0); e != nil {
			return nil, nil, nil, e
		}
	} else if !errors.Is(e, os.ErrNotExist) {
		return nil, nil, nil, errors.New("private credential lock unavailable")
	}
	lock, err := os.OpenFile(lockPath, os.O_CREATE|os.O_RDWR|syscall.O_NOFOLLOW|syscall.O_NONBLOCK|syscall.O_CLOEXEC, 0600)
	if err != nil {
		return nil, nil, nil, errors.New("private credential lock open refused")
	}
	s.lock = lock
	lockInfo, err := lock.Stat()
	if err != nil {
		return nil, nil, nil, errors.New("private credential lock unavailable")
	}
	if s.lockID, err = privateCredentialFile(lockInfo, 0); err != nil {
		return nil, nil, nil, err
	}
	if err = syscall.Flock(int(lock.Fd()), syscall.LOCK_EX|syscall.LOCK_NB); err != nil {
		return nil, nil, nil, errors.New("private credentials already owned")
	}
	raw, tokenID, err := s.read("tokens.json")
	if err != nil {
		return nil, nil, nil, err
	}
	var tokens Tokens
	if json.Unmarshal(raw, &tokens) != nil || str(tokens, "_client_id") == "" || str(tokens, "_username") == "" || str(tokens, "accesstoken") == "" {
		return nil, nil, nil, errors.New("valid paired credentials required")
	}
	cert, certID, err := s.read("vidaa_cert.pem")
	if err != nil {
		return nil, nil, nil, err
	}
	key, keyID, err := s.read("vidaa_key.pem")
	if err != nil {
		return nil, nil, nil, err
	}
	pair, err := tls.X509KeyPair(cert, key)
	if err != nil {
		return nil, nil, nil, errors.New("private client certificate rejected")
	}
	s.tokenID, s.tokenHash = tokenID, sha256.Sum256(raw)
	s.certID, s.certHash = certID, sha256.Sum256(cert)
	s.keyID, s.keyHash = keyID, sha256.Sum256(key)
	s.clientID, s.username = str(tokens, "_client_id"), str(tokens, "_username")
	keep = true
	// Same broker-certificate policy as the existing loopback prototype. This
	// does not establish disconnected operation or authenticate a remote broker.
	return s, tokens, &tls.Config{Certificates: []tls.Certificate{pair}, InsecureSkipVerify: true, MinVersion: tls.VersionTLS12}, nil
}

// SaveTokens is explicit, bounded and conditional on our prior token snapshot.
// It preserves unknown fields from the verified stored snapshot and never
// changes pairing identity. Supplied fields replace matching stored fields.
// Errors after rename report publication separately so callers cannot retry an
// uncertain refresh. Actual TV token refresh remains disabled/unverified.
func (s *privateCredentialStore) SaveTokens(tokens Tokens) (published bool, err error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return false, errors.New("private credential store closed")
	}
	if s.uncertain {
		return false, errors.New("private token publication requires reconciliation")
	}
	if err := s.checkCertificateFiles(); err != nil {
		return false, err
	}
	if str(tokens, "_client_id") != s.clientID || str(tokens, "_username") != s.username || str(tokens, "accesstoken") == "" {
		return false, errors.New("token update changes pairing identity")
	}
	previous, id, err := s.read("tokens.json")
	if err != nil {
		return false, err
	}
	if id != s.tokenID || sha256.Sum256(previous) != s.tokenHash {
		return false, errors.New("token file changed outside this store")
	}
	var merged Tokens
	if json.Unmarshal(previous, &merged) != nil || merged == nil {
		return false, errors.New("stored token snapshot invalid")
	}
	for key, value := range tokens {
		merged[key] = value
	}
	raw, err := json.Marshal(merged)
	if err != nil || len(raw) > credentialLimit {
		return false, errors.New("token update serialization refused")
	}
	f, err := os.CreateTemp(s.directory, ".tokens-local-*")
	if err != nil {
		return false, errors.New("private token staging failed")
	}
	name := f.Name()
	tempInfo, err := f.Stat()
	if err != nil {
		f.Close()
		return false, errors.New("private token staging identity unavailable")
	}
	tempID, err := privateCredentialFile(tempInfo, 0)
	if err != nil {
		f.Close()
		return false, err
	}
	defer func() {
		// Keep uncertain/replaced entries for inspection; never unlink a foreign
		// file merely because it occupies our temporary pathname.
		if s.checkDirectory() != nil {
			return
		}
		entry, e := os.Lstat(name)
		if e != nil {
			return
		}
		id, e := privateCredentialFile(entry, credentialLimit)
		if e == nil && id == tempID {
			_ = os.Remove(name)
		}
	}()
	if err = f.Chmod(0600); err == nil {
		_, err = f.Write(raw)
	}
	if err == nil {
		err = f.Sync()
	}
	closeErr := f.Close()
	if err != nil || closeErr != nil {
		return false, errors.New("private token staging sync failed")
	}
	return s.publishStagedToken(name, tempID, raw)
}

// Caller holds s.mu. Keep this commit boundary separate so filesystem fault
// fixtures can exercise observed staging replacement and uncertain durability.
func (s *privateCredentialStore) publishStagedToken(name string, tempID nativeFileIdentity, raw []byte) (bool, error) {
	if s.closed || s.uncertain || filepath.Dir(name) != s.directory || !strings.HasPrefix(filepath.Base(name), ".tokens-local-") {
		return false, errors.New("private token publication scope refused")
	}
	// Revalidate after staging; a different writer is never silently overwritten.
	previous, id, err := s.read("tokens.json")
	if err != nil {
		return false, err
	}
	if id != s.tokenID || sha256.Sum256(previous) != s.tokenHash {
		return false, errors.New("token file changed before publication")
	}
	staged, stagedID, err := s.read(filepath.Base(name))
	if err != nil || stagedID != tempID || len(staged) != len(raw) || sha256.Sum256(staged) != sha256.Sum256(raw) {
		return false, errors.New("private token staging changed before publication")
	}
	if err = os.Rename(name, filepath.Join(s.directory, "tokens.json")); err != nil {
		return false, errors.New("private token publication failed")
	}
	// Publication has happened even if readback or durability confirmation fails.
	// Poison further writes until an explicit close/reopen reconciles disk state.
	s.uncertain = true
	committed, newID, readErr := s.read("tokens.json")
	if readErr != nil || sha256.Sum256(committed) != sha256.Sum256(raw) {
		return true, errors.New("published token readback failed")
	}
	s.tokenID, s.tokenHash = newID, sha256.Sum256(raw)
	if s.syncDirectory() != nil {
		return true, errors.New("token published but directory sync failed")
	}
	s.uncertain = false
	return true, nil
}

func (s *privateCredentialStore) Close() error {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.closed {
		return nil
	}
	s.closed = true
	var failures []error
	if s.lock != nil {
		failures = append(failures, s.lock.Close())
	}
	if s.parent != nil {
		failures = append(failures, s.parent.Close())
	}
	return errors.Join(failures...)
}

// Maintenance check only: acquire/release the local lock and validate the three
// files without any MQTT/HTTP listener or refresh. May create an empty0600
// control.lock; never changes token, certificate or key contents.
func checkPrivateCredentialDirectory(directory, assets string, output io.Writer) error {
	if directory == "" {
		return errors.New("explicit private credential directory required")
	}
	var roots []string
	if assets != "" {
		roots = []string{assets}
	}
	store, _, _, err := openPrivateCredentialStore(directory, roots)
	if err != nil {
		return err
	}
	if err = store.Close(); err != nil {
		return errors.New("private credential lock release failed")
	}
	return json.NewEncoder(output).Encode(map[string]any{"ok": true, "checkOnly": true, "networkUsed": false, "tokensChanged": false, "tokenRefreshEnabled": false, "assetRootsChecked": len(roots), "layout": "modern-private-three-file"})
}

func validateCredentialCheckOptions(lease int, refresh, preview, returning, retained bool, directory string, uid int64, pid int, app, apps string) error {
	if lease != 0 || refresh || preview || returning || retained || directory != "" || uid != -1 || pid != 0 || app != "" || apps != "" {
		return errors.New("private credential check cannot be combined with service or preview options")
	}
	return nil
}

func validateCredentialCheckFlagNames(names []string) error {
	for _, name := range names {
		if name != "check-private-credentials" && name != "keys" && name != "assets" {
			return errors.New("private credential check accepts only keys and optional assets")
		}
	}
	return nil
}
