package main

import (
	"crypto/rand"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"sort"
	"strings"
	"syscall"
)

const marker = "arcglass-inert-releases-v1\n"

type fileID struct{ Dev, Ino uint64 }
type selection struct {
	Schema     int    `json:"schema"`
	Generation uint64 `json:"generation"`
	Current    string `json:"current"`
	Previous   string `json:"previous"`
}
type journal struct {
	Schema    int       `json:"schema"`
	BeforeSHA string    `json:"beforeSHA"`
	AfterSHA  string    `json:"afterSHA"`
	After     selection `json:"after"`
	Operation string    `json:"operation"`
}
type store struct {
	root                       string
	parent, lock               *os.File
	rootID, lockID, releasesID fileID
	fault                      func(string) error
	available                  func() (uint64, error)
}
type operationResult struct {
	OK         bool       `json:"ok"`
	Published  bool       `json:"published"`
	Uncertain  bool       `json:"uncertain"`
	State      *selection `json:"state,omitempty"`
	StateSHA   string     `json:"stateSHA,omitempty"`
	PendingSHA string     `json:"pendingSHA,omitempty"`
	Error      string     `json:"error,omitempty"`
}

func id(info os.FileInfo) (fileID, error) {
	s, ok := info.Sys().(*syscall.Stat_t)
	if !ok {
		return fileID{}, errors.New("filesystem identity unavailable")
	}
	return fileID{uint64(s.Dev), uint64(s.Ino)}, nil
}
func owned(info os.FileInfo) bool {
	s, ok := info.Sys().(*syscall.Stat_t)
	return ok && s.Uid == uint32(os.Geteuid())
}
func regular(info os.FileInfo, mode os.FileMode, maximum int64) bool {
	s, ok := info.Sys().(*syscall.Stat_t)
	return ok && owned(info) && info.Mode().IsRegular() && info.Mode().Perm() == mode && info.Mode()&(os.ModeSetuid|os.ModeSetgid|os.ModeSticky) == 0 && s.Nlink == 1 && info.Size() >= 0 && info.Size() <= maximum
}
func directory(info os.FileInfo, mode os.FileMode) bool {
	return owned(info) && info.IsDir() && info.Mode().Perm() == mode && info.Mode()&(os.ModeSetuid|os.ModeSetgid|os.ModeSticky) == 0
}
func validateRootPath(root string, existing bool) error {
	if !filepath.IsAbs(root) || filepath.Clean(root) != root || root == "/" || root == "/tmp" || root == "/var/local" || root == "/APPS" {
		return errors.New("explicit dedicated canonical root required")
	}
	parent := filepath.Dir(root)
	current := "/"
	for _, part := range strings.Split(strings.TrimPrefix(parent, "/"), "/") {
		if part == "" {
			continue
		}
		current = filepath.Join(current, part)
		info, e := os.Lstat(current)
		if e != nil {
			return e
		}
		stat, ok := info.Sys().(*syscall.Stat_t)
		if !ok || !info.IsDir() || info.Mode()&os.ModeSymlink != 0 || stat.Uid != 0 && stat.Uid != uint32(os.Geteuid()) || info.Mode().Perm()&0022 != 0 && info.Mode()&os.ModeSticky == 0 {
			return errors.New("unprotected installer ancestor refused")
		}
	}
	if existing {
		info, e := os.Lstat(root)
		if e != nil || !directory(info, 0755) {
			return errors.New("installer root metadata refused")
		}
	}
	return nil
}
func writeNew(name string, raw []byte, mode os.FileMode) error {
	f, e := os.OpenFile(name, os.O_WRONLY|os.O_CREATE|os.O_EXCL|syscall.O_NOFOLLOW|syscall.O_CLOEXEC, 0600)
	if e != nil {
		return e
	}
	if _, e = f.Write(raw); e == nil {
		e = f.Chmod(mode)
	}
	if e == nil {
		e = f.Sync()
	}
	return errors.Join(e, f.Close())
}
func syncDir(name string) error {
	f, e := os.OpenFile(name, os.O_RDONLY|syscall.O_DIRECTORY|syscall.O_NOFOLLOW|syscall.O_CLOEXEC, 0)
	if e != nil {
		return e
	}
	return errors.Join(f.Sync(), f.Close())
}
func initialize(root string) error {
	if e := validateRootPath(root, false); e != nil {
		return e
	}
	if e := os.Mkdir(root, 0755); e != nil {
		return errors.New("installer root must not already exist")
	}
	if e := os.Chmod(root, 0755); e != nil {
		return e
	}
	if e := os.Mkdir(filepath.Join(root, "releases"), 0755); e != nil {
		return e
	}
	if e := os.Chmod(filepath.Join(root, "releases"), 0755); e != nil {
		return e
	}
	if e := writeNew(filepath.Join(root, ".marker"), []byte(marker), 0444); e != nil {
		return e
	}
	if e := writeNew(filepath.Join(root, ".lock"), nil, 0600); e != nil {
		return e
	}
	raw, _ := json.Marshal(selection{Schema: 1})
	if e := writeNew(filepath.Join(root, "state.json"), raw, 0600); e != nil {
		return e
	}
	if e := syncDir(filepath.Join(root, "releases")); e != nil {
		return e
	}
	if e := syncDir(root); e != nil {
		return e
	}
	return syncDir(filepath.Dir(root))
}
func openStore(root string) (*store, error) {
	if e := validateRootPath(root, true); e != nil {
		return nil, e
	}
	info, e := os.Lstat(root)
	if e != nil {
		return nil, e
	}
	rootID, e := id(info)
	if e != nil {
		return nil, e
	}
	parent, e := os.OpenFile(root, os.O_RDONLY|syscall.O_DIRECTORY|syscall.O_NOFOLLOW|syscall.O_CLOEXEC, 0)
	if e != nil {
		return nil, e
	}
	s := &store{root: root, parent: parent, rootID: rootID}
	keep := false
	defer func() {
		if !keep {
			s.close()
		}
	}()
	if e = s.checkRoot(); e != nil {
		return nil, e
	}
	raw, e := s.read(".marker", 0444, 128)
	if e != nil || string(raw) != marker {
		return nil, errors.New("installer initialization marker refused")
	}
	lockInfo, e := os.Lstat(filepath.Join(root, ".lock"))
	if e != nil || !regular(lockInfo, 0600, 0) {
		return nil, errors.New("installer lock refused")
	}
	s.lockID, _ = id(lockInfo)
	s.lock, e = os.OpenFile(filepath.Join(root, ".lock"), os.O_RDWR|syscall.O_NOFOLLOW|syscall.O_CLOEXEC, 0)
	if e != nil {
		return nil, e
	}
	if e = s.checkRoot(); e != nil {
		return nil, e
	}
	if e = syscall.Flock(int(s.lock.Fd()), syscall.LOCK_EX|syscall.LOCK_NB); e != nil {
		return nil, errors.New("installer already owned")
	}
	entries, e := os.ReadDir(root)
	if e != nil {
		return nil, e
	}
	for _, entry := range entries {
		name := entry.Name()
		if name != ".marker" && name != ".lock" && name != "state.json" && name != "releases" && name != "pending.json" && !strings.HasPrefix(name, ".state-") {
			return nil, errors.New("unknown installer root entry")
		}
	}
	if info, e = os.Lstat(filepath.Join(root, "releases")); e != nil || !directory(info, 0755) {
		return nil, errors.New("release directory refused")
	}
	s.releasesID, _ = id(info)
	s.available = func() (uint64, error) {
		var stat syscall.Statfs_t
		if e := syscall.Statfs(root, &stat); e != nil {
			return 0, e
		}
		if stat.Bsize <= 0 || uint64(stat.Bavail) > ^uint64(0)/uint64(stat.Bsize) {
			return 0, errors.New("invalid filesystem capacity")
		}
		return uint64(stat.Bavail) * uint64(stat.Bsize), nil
	}
	keep = true
	return s, nil
}
func (s *store) close() {
	if s.lock != nil {
		s.lock.Close()
	}
	if s.parent != nil {
		s.parent.Close()
	}
}
func (s *store) checkRoot() error {
	if e := validateRootPath(s.root, true); e != nil {
		return e
	}
	info, e := os.Lstat(s.root)
	if e != nil {
		return e
	}
	current, e := id(info)
	if e != nil || current != s.rootID {
		return errors.New("installer root changed")
	}
	pinned, e := s.parent.Stat()
	if e != nil {
		return e
	}
	pinID, e := id(pinned)
	if e != nil || pinID != s.rootID {
		return errors.New("installer descriptor changed")
	}
	if s.lock != nil {
		a, e := s.lock.Stat()
		if e != nil {
			return e
		}
		ai, e := id(a)
		if e != nil || !regular(a, 0600, 0) || ai != s.lockID {
			return errors.New("installer lock descriptor changed")
		}
		b, e := os.Lstat(filepath.Join(s.root, ".lock"))
		if e != nil {
			return e
		}
		bi, e := id(b)
		if e != nil || !regular(b, 0600, 0) || bi != s.lockID {
			return errors.New("installer lock changed")
		}
	}
	if s.releasesID != (fileID{}) {
		entry, e := os.Lstat(filepath.Join(s.root, "releases"))
		if e != nil {
			return e
		}
		current, e := id(entry)
		if e != nil || !directory(entry, 0755) || current != s.releasesID {
			return errors.New("release parent changed")
		}
	}
	return nil
}
func (s *store) read(name string, mode os.FileMode, maximum int64) ([]byte, error) {
	if e := s.checkRoot(); e != nil {
		return nil, e
	}
	p := filepath.Join(s.root, name)
	before, e := os.Lstat(p)
	if e != nil {
		return nil, e
	}
	if !regular(before, mode, maximum) {
		return nil, errors.New("installer metadata file refused")
	}
	beforeID, _ := id(before)
	f, e := os.OpenFile(p, os.O_RDONLY|syscall.O_NOFOLLOW|syscall.O_NONBLOCK|syscall.O_CLOEXEC, 0)
	if e != nil {
		return nil, e
	}
	defer f.Close()
	opened, e := f.Stat()
	if e != nil {
		return nil, e
	}
	openedID, _ := id(opened)
	if !regular(opened, mode, maximum) || openedID != beforeID {
		return nil, errors.New("metadata replaced during open")
	}
	raw, e := io.ReadAll(io.LimitReader(f, maximum+1))
	if e != nil {
		return nil, e
	}
	after, e := os.Lstat(p)
	if e != nil {
		return nil, e
	}
	afterID, _ := id(after)
	if len(raw) > int(maximum) || int64(len(raw)) != before.Size() || !regular(after, mode, maximum) || afterID != beforeID || !after.ModTime().Equal(before.ModTime()) {
		return nil, errors.New("metadata changed during read")
	}
	return raw, s.checkRoot()
}
func validateSelection(v selection) error {
	if v.Schema != 1 || v.Generation == ^uint64(0) || v.Current != "" && !hashPattern.MatchString(v.Current) || v.Previous != "" && !hashPattern.MatchString(v.Previous) || v.Current != "" && v.Current == v.Previous {
		return errors.New("selection state refused")
	}
	return nil
}
func (s *store) state() (selection, string, error) {
	var v selection
	raw, e := s.read("state.json", 0600, 16384)
	if e != nil {
		return v, "", e
	}
	if !fieldCount(raw, 4) {
		return v, "", errors.New("selection fields missing")
	}
	if e = decode(raw, &v); e != nil {
		return v, "", e
	}
	return v, digest(raw), validateSelection(v)
}
func (s *store) hasPending() bool {
	_, e := os.Lstat(filepath.Join(s.root, "pending.json"))
	return !errors.Is(e, os.ErrNotExist)
}
func (s *store) fail(point string) error {
	if s.fault != nil {
		return s.fault(point)
	}
	return nil
}
func (s *store) validateRelease(release string) error {
	if !hashPattern.MatchString(release) {
		return errors.New("release identity refused")
	}
	base := "releases/" + release
	info, e := os.Lstat(filepath.Join(s.root, base))
	if e != nil || !directory(info, 0555) {
		return errors.New("immutable release directory refused")
	}
	raw, e := s.read(base+"/manifest.json", 0444, maxManifest)
	if e != nil {
		return e
	}
	if digest(raw) != release {
		return errors.New("release manifest identity changed")
	}
	m, e := parseManifest(raw)
	if e != nil {
		return e
	}
	expected := map[string]artifact{"manifest.json": {Name: "manifest.json", Mode: 0444, Bytes: int64(len(raw)), SHA256: digest(raw)}}
	dirs := map[string]bool{".": true}
	for _, f := range m.Files {
		expected[f.Name] = f
		for p := filepath.Dir(f.Name); p != "."; p = filepath.Dir(p) {
			dirs[p] = true
		}
	}
	seen := map[string]bool{}
	e = filepath.WalkDir(filepath.Join(s.root, base), func(p string, d os.DirEntry, walkErr error) error {
		if walkErr != nil {
			return walkErr
		}
		relative, e := filepath.Rel(filepath.Join(s.root, base), p)
		if e != nil {
			return e
		}
		st, e := os.Lstat(p)
		if e != nil {
			return e
		}
		if d.IsDir() {
			if !dirs[relative] || !directory(st, 0555) {
				return errors.New("release directory drift")
			}
			return nil
		}
		f, ok := expected[relative]
		if !ok || seen[relative] || !regular(st, os.FileMode(f.Mode), f.Bytes) || st.Size() != f.Bytes {
			return errors.New("release membership/metadata drift")
		}
		seen[relative] = true
		handle, e := os.OpenFile(p, os.O_RDONLY|syscall.O_NOFOLLOW|syscall.O_NONBLOCK|syscall.O_CLOEXEC, 0)
		if e != nil {
			return e
		}
		defer handle.Close()
		opened, e := handle.Stat()
		if e != nil {
			return e
		}
		a, _ := id(st)
		b, _ := id(opened)
		if a != b {
			return errors.New("release file changed")
		}
		sha := sha256.New()
		n, e := io.Copy(sha, io.LimitReader(handle, f.Bytes+1))
		if e != nil || n != f.Bytes || hex.EncodeToString(sha.Sum(nil)) != f.SHA256 {
			return errors.New("release content drift")
		}
		return nil
	})
	if e != nil {
		return e
	}
	if len(seen) != len(expected) {
		return errors.New("release files missing")
	}
	return s.checkRoot()
}
func (s *store) validateSelected(v selection) error {
	for _, r := range []string{v.Current, v.Previous} {
		if r != "" {
			if e := s.validateRelease(r); e != nil {
				return e
			}
		}
	}
	return nil
}
func (s *store) inspect() (map[string]any, error) {
	v, sha, e := s.state()
	if e != nil {
		return nil, e
	}
	if e = s.validateSelected(v); e != nil {
		return nil, e
	}
	result := map[string]any{"schema": 1, "state": v, "stateSHA": sha, "runtimeStarted": false, "startupEnabled": false, "defaultLauncherChanged": false}
	if s.hasPending() {
		raw, e := s.read("pending.json", 0600, 16384)
		if e != nil {
			return nil, e
		}
		j, e := parseJournal(raw)
		if e != nil {
			return nil, e
		}
		status := "foreign-state"
		if sha == j.BeforeSHA {
			status = "unpublished"
		}
		if sha == j.AfterSHA {
			status = "published"
		}
		result["pendingSHA"], result["pendingStatus"] = digest(raw), status
	}
	entries, e := os.ReadDir(filepath.Join(s.root, "releases"))
	if e != nil {
		return nil, e
	}
	var inert []string
	for _, entry := range entries {
		if entry.Name() != v.Current && entry.Name() != v.Previous {
			inert = append(inert, entry.Name())
		}
	}
	sort.Strings(inert)
	result["unselectedEntries"] = inert
	return result, nil
}
func parseJournal(raw []byte) (journal, error) {
	var j journal
	if !fieldCount(raw, 5) {
		return j, errors.New("pending fields missing")
	}
	var fields map[string]json.RawMessage
	json.Unmarshal(raw, &fields)
	if !fieldCount(fields["after"], 4) {
		return j, errors.New("pending selection fields missing")
	}
	if e := decode(raw, &j); e != nil {
		return j, e
	}
	after, _ := json.Marshal(j.After)
	if j.Schema != 1 || !hashPattern.MatchString(j.BeforeSHA) || digest(after) != j.AfterSHA || validateSelection(j.After) != nil || j.Operation != "install" && j.Operation != "select" && j.Operation != "rollback" {
		return j, errors.New("pending journal refused")
	}
	return j, nil
}
func (s *store) commit(before selection, beforeSHA string, after selection, operation string) operationResult {
	result := operationResult{}
	failure := func(e error) operationResult {
		result.Error = e.Error()
		result.Uncertain = result.Published || s.hasPending()
		return result
	}
	if s.hasPending() {
		return failure(errors.New("pending operation requires explicit reconciliation"))
	}
	if e := validateSelection(after); e != nil {
		return failure(e)
	}
	if e := s.validateSelected(before); e != nil {
		return failure(e)
	}
	if e := s.validateSelected(after); e != nil {
		return failure(e)
	}
	current, sha, e := s.state()
	if e != nil {
		return failure(e)
	}
	if sha != beforeSHA || current != before {
		return failure(errors.New("selection state changed"))
	}
	raw, _ := json.Marshal(after)
	j := journal{1, beforeSHA, digest(raw), after, operation}
	journalRaw, _ := json.Marshal(j)
	if e = s.fail("before-journal"); e != nil {
		return failure(e)
	}
	if e = writeNew(filepath.Join(s.root, "pending.json"), journalRaw, 0600); e != nil {
		return failure(e)
	}
	if e = s.parent.Sync(); e != nil {
		return failure(e)
	}
	if e = s.fail("after-journal"); e != nil {
		return failure(e)
	}
	temp, e := os.CreateTemp(s.root, ".state-")
	if e != nil {
		return failure(e)
	}
	name := temp.Name()
	if _, e = temp.Write(raw); e == nil {
		e = temp.Sync()
	}
	if closeErr := temp.Close(); e == nil {
		e = closeErr
	}
	if e != nil {
		return failure(e)
	}
	_, sha, e = s.state()
	if e != nil {
		return failure(e)
	}
	if sha != beforeSHA {
		return failure(errors.New("selection changed before publication"))
	}
	staged, e := s.read(filepath.Base(name), 0600, 16384)
	if e != nil || digest(staged) != j.AfterSHA {
		return failure(errors.New("selection staging changed"))
	}
	if e = s.fail("before-rename"); e != nil {
		return failure(e)
	}
	if e = os.Rename(name, filepath.Join(s.root, "state.json")); e != nil {
		return failure(e)
	}
	result.Published = true
	result.State = &after
	result.StateSHA = j.AfterSHA
	if e = s.fail("after-rename"); e != nil {
		return failure(e)
	}
	if e = s.parent.Sync(); e != nil {
		return failure(e)
	}
	_, sha, e = s.state()
	if e != nil || sha != j.AfterSHA {
		return failure(errors.New("selection readback failed"))
	}
	if e = s.fail("after-state-sync"); e != nil {
		return failure(e)
	}
	currentJournal, e := s.read("pending.json", 0600, 16384)
	if e != nil || digest(currentJournal) != digest(journalRaw) {
		return failure(errors.New("pending journal changed"))
	}
	if e = os.Remove(filepath.Join(s.root, "pending.json")); e != nil {
		return failure(e)
	}
	if e = s.parent.Sync(); e != nil {
		return failure(e)
	}
	result.OK = true
	return result
}
func (s *store) selectRelease(release, expected, operation string) operationResult {
	before, sha, e := s.state()
	if e != nil {
		return operationResult{Error: e.Error()}
	}
	if expected != sha {
		return operationResult{Error: "expected state hash does not match"}
	}
	if before.Current == release {
		return operationResult{Error: "release already selected"}
	}
	after := selection{1, before.Generation + 1, release, before.Current}
	return s.commit(before, sha, after, operation)
}
func (s *store) rollback(expected string) operationResult {
	before, sha, e := s.state()
	if e != nil {
		return operationResult{Error: e.Error()}
	}
	if expected != sha {
		return operationResult{Error: "expected state hash does not match"}
	}
	if before.Current == "" && before.Previous == "" {
		return operationResult{Error: "no release to roll back"}
	}
	// Empty previous explicitly deselects the first installed release. No service
	// is started/stopped and no stock launcher state is modified.
	after := selection{1, before.Generation + 1, before.Previous, before.Current}
	return s.commit(before, sha, after, "rollback")
}
func (s *store) reconcile(expectedPending string) operationResult {
	raw, e := s.read("pending.json", 0600, 16384)
	if e != nil {
		return operationResult{Error: e.Error()}
	}
	if digest(raw) != expectedPending {
		return operationResult{Error: "expected pending hash does not match"}
	}
	j, e := parseJournal(raw)
	if e != nil {
		return operationResult{Error: e.Error()}
	}
	state, sha, e := s.state()
	if e != nil {
		return operationResult{Error: e.Error()}
	}
	if sha != j.BeforeSHA && sha != j.AfterSHA {
		return operationResult{Error: "foreign selection state; retained for inspection", Uncertain: true}
	}
	if e = s.validateSelected(state); e != nil {
		return operationResult{Error: e.Error(), Uncertain: true}
	}
	if e = s.parent.Sync(); e != nil {
		return operationResult{Error: e.Error(), Uncertain: true}
	}
	again, e := s.read("pending.json", 0600, 16384)
	if e != nil || digest(again) != expectedPending {
		return operationResult{Error: "pending journal changed", Uncertain: true}
	}
	if e = os.Remove(filepath.Join(s.root, "pending.json")); e != nil {
		return operationResult{Error: e.Error(), Uncertain: true}
	}
	if e = s.parent.Sync(); e != nil {
		return operationResult{Error: e.Error(), Uncertain: true}
	}
	return operationResult{OK: true, Published: sha == j.AfterSHA, State: &state, StateSHA: sha}
}
func randomName() string {
	var b [8]byte
	if _, e := rand.Read(b[:]); e != nil {
		panic(e)
	}
	return hex.EncodeToString(b[:])
}
func (s *store) install(archive, expected string) operationResult {
	if s.hasPending() {
		return operationResult{Error: "pending operation requires explicit reconciliation", Uncertain: true}
	}
	before, sha, e := s.state()
	if e != nil {
		return operationResult{Error: e.Error()}
	}
	if sha != expected {
		return operationResult{Error: "expected state hash does not match"}
	}
	if e = s.validateSelected(before); e != nil {
		return operationResult{Error: e.Error()}
	}
	a, e := os.OpenFile(archive, os.O_RDONLY|syscall.O_NOFOLLOW|syscall.O_NONBLOCK|syscall.O_CLOEXEC, 0)
	if e != nil {
		return operationResult{Error: e.Error()}
	}
	defer a.Close()
	info, e := a.Stat()
	if e != nil || !info.Mode().IsRegular() {
		return operationResult{Error: "archive is not a regular file"}
	}
	pkg, e := readPackage(a, nil)
	if e != nil {
		return operationResult{Error: e.Error()}
	}
	var payload uint64
	for _, file := range pkg.Manifest.Files {
		payload += uint64(file.Bytes)
	}
	free, e := s.available()
	if e != nil {
		return operationResult{Error: e.Error()}
	}
	if free < payload+uint64(len(pkg.Raw))+(1<<20)+(32<<20) {
		return operationResult{Error: "release staging would violate 32MiB free-space reserve"}
	}
	target := filepath.Join(s.root, "releases", pkg.ID)
	if _, e = os.Lstat(target); !errors.Is(e, os.ErrNotExist) {
		return operationResult{Error: "release already exists; inspect/select explicitly"}
	}
	stage := filepath.Join(s.root, "releases", "stage-"+randomName())
	if e = os.Mkdir(stage, 0700); e != nil {
		return operationResult{Error: e.Error()}
	}
	copied, e := readPackage(a, func(f artifact, body io.Reader) error {
		p := filepath.Join(stage, f.Name)
		if e := os.MkdirAll(filepath.Dir(p), 0700); e != nil {
			return e
		}
		out, e := os.OpenFile(p, os.O_WRONLY|os.O_CREATE|os.O_EXCL|syscall.O_NOFOLLOW|syscall.O_CLOEXEC, 0600)
		if e != nil {
			return e
		}
		n, e := io.Copy(out, io.LimitReader(body, f.Bytes+1))
		if e == nil && n != f.Bytes {
			e = errors.New("staged file length changed")
		}
		if e == nil {
			e = out.Chmod(os.FileMode(f.Mode))
		}
		if e == nil {
			e = out.Sync()
		}
		return errors.Join(e, out.Close())
	})
	if e != nil || copied.ID != pkg.ID || copied.ArchiveSHA != pkg.ArchiveSHA {
		return operationResult{Error: fmt.Sprintf("archive changed while staging; inert stage retained: %s", filepath.Base(stage))}
	}
	if e = writeNew(filepath.Join(stage, "manifest.json"), pkg.Raw, 0444); e != nil {
		return operationResult{Error: e.Error()}
	}
	e = filepath.WalkDir(stage, func(p string, d os.DirEntry, walkErr error) error {
		if walkErr != nil {
			return walkErr
		}
		if d.IsDir() {
			if e := os.Chmod(p, 0555); e != nil {
				return e
			}
			return syncDir(p)
		}
		return nil
	})
	if e != nil {
		return operationResult{Error: e.Error()}
	}
	if e = s.checkRoot(); e != nil {
		return operationResult{Error: e.Error()}
	}
	if e = os.Rename(stage, target); e != nil {
		return operationResult{Error: e.Error()}
	}
	if e = syncDir(filepath.Join(s.root, "releases")); e != nil {
		return operationResult{Error: e.Error()}
	}
	if e = s.validateRelease(pkg.ID); e != nil {
		return operationResult{Error: e.Error()}
	}
	return s.selectRelease(pkg.ID, expected, "install")
}
