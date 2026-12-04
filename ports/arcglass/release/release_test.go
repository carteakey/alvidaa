package main

import (
	"archive/tar"
	"bytes"
	"encoding/json"
	"errors"
	"io"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"syscall"
	"testing"
)

func scratch(t *testing.T) string {
	t.Helper()
	p, e := filepath.EvalSymlinks(t.TempDir())
	if e != nil {
		t.Fatal(e)
	}
	t.Cleanup(func() {
		filepath.WalkDir(p, func(name string, d os.DirEntry, e error) error {
			if e == nil && d.IsDir() {
				os.Chmod(name, 0700)
			}
			return nil
		})
	})
	return p
}
func fixture(t *testing.T, label string, mutate func(*manifest, map[string][]byte)) string {
	t.Helper()
	m := manifest{Schema: 1, Label: label, Runtime: "finite-native-preview", RequiresRuntimeStaging: true}
	config, _ := json.Marshal(releaseConfig{Schema: 1, RequiresRuntimeStaging: true, ControlLeaseMaxSeconds: 120, InputLeaseMaxSeconds: 60, NativeSessionMaxSeconds: 80})
	files := map[string][]byte{"control-LICENSE.txt": []byte("fixture-license"), "client": []byte(label + " fixture"), "input-host": []byte("fixture"), "control": []byte("fixture"), "guard.js": []byte("fixture"), "host.html": []byte("fixture"), "retained-host.html": []byte("fixture"), "release-config.json": config, "pack/wallpapers.txt": []byte("fixture"), "pack/wall-fixture/wallpaper.rgb": []byte("rgb")}
	for name, body := range files {
		mode := int64(0444)
		if name == "client" || name == "control" || name == "input-host" {
			mode = 0555
		}
		m.Files = append(m.Files, artifact{name, int64(len(body)), mode, digest(body)})
	}
	if mutate != nil {
		mutate(&m, files)
	}
	raw, _ := json.Marshal(m)
	file, e := os.CreateTemp(scratch(t), "fixture-*.tar")
	if e != nil {
		t.Fatal(e)
	}
	w := tar.NewWriter(file)
	header := func(name string, mode, size int64) {
		if e = w.WriteHeader(&tar.Header{Name: name, Mode: mode, Size: size, Typeflag: tar.TypeReg, Format: tar.FormatUSTAR}); e != nil {
			t.Fatal(e)
		}
	}
	header("manifest.json", 0444, int64(len(raw)))
	w.Write(raw)
	for _, f := range sortedFiles(m) {
		header(f.Name, f.Mode, int64(len(files[f.Name])))
		w.Write(files[f.Name])
	}
	if e = w.Close(); e != nil {
		t.Fatal(e)
	}
	file.Close()
	return file.Name()
}
func setup(t *testing.T) (*store, string) {
	t.Helper()
	root := filepath.Join(scratch(t), "own-releases")
	if e := initialize(root); e != nil {
		t.Fatal(e)
	}
	s, e := openStore(root)
	if e != nil {
		t.Fatal(e)
	}
	t.Cleanup(s.close)
	return s, root
}
func stateHash(t *testing.T, s *store) string {
	t.Helper()
	_, sha, e := s.state()
	if e != nil {
		t.Fatal(e)
	}
	return sha
}
func installFixture(t *testing.T, s *store, label string) operationResult {
	t.Helper()
	r := s.install(fixture(t, label, nil), stateHash(t, s))
	if !r.OK {
		t.Fatal(r)
	}
	return r
}

func TestInstallSelectRollbackAndFirstReleaseDeselection(t *testing.T) {
	s, _ := setup(t)
	first := installFixture(t, s, "one")
	second := installFixture(t, s, "two")
	if second.State.Current == first.State.Current || second.State.Previous != first.State.Current || second.State.Generation != 2 {
		t.Fatal("selection not versioned")
	}
	back := s.rollback(second.StateSHA)
	if !back.OK || back.State.Current != first.State.Current || back.State.Previous != second.State.Current {
		t.Fatal("rollback", back)
	}
	if r := s.selectRelease(second.State.Current, back.StateSHA, "select"); !r.OK {
		t.Fatal(r)
	}
	other, _ := setup(t)
	installed := installFixture(t, other, "first")
	clear := other.rollback(installed.StateSHA)
	if !clear.OK || clear.State.Current != "" || clear.State.Previous != installed.State.Current {
		t.Fatal("first release deselection", clear)
	}
	report, e := other.inspect()
	if e != nil || report["runtimeStarted"] != false || report["startupEnabled"] != false || report["defaultLauncherChanged"] != false {
		t.Fatal("runtime/boot policy")
	}
}
func TestArchivePolicyHashAndTraversalRefusals(t *testing.T) {
	for _, kind := range []string{"startup", "default", "production", "staging", "path", "duplicate", "hash", "enabled-config", "config-null"} {
		t.Run(kind, func(t *testing.T) {
			archive := fixture(t, "bad", func(m *manifest, files map[string][]byte) {
				switch kind {
				case "startup":
					m.StartupEnabled = true
				case "default":
					m.DefaultLauncher = true
				case "production":
					m.ProductionReady = true
				case "staging":
					m.RequiresRuntimeStaging = false
				case "path":
					old := m.Files[0].Name
					m.Files[0].Name = "../outside"
					files["../outside"] = files[old]
				case "duplicate":
					m.Files = append(m.Files, m.Files[0])
				case "hash":
					m.Files[0].SHA256 = strings.Repeat("0", 64)
				case "enabled-config", "config-null":
					for i := range m.Files {
						if m.Files[i].Name == "release-config.json" {
							old := files["release-config.json"]
							value := []byte("true")
							if kind == "config-null" {
								value = []byte("null")
							}
							raw := bytes.Replace(old, []byte(`"startupEnabled":false`), append([]byte(`"startupEnabled":`), value...), 1)
							files["release-config.json"] = raw
							m.Files[i].Bytes = int64(len(raw))
							m.Files[i].SHA256 = digest(raw)
						}
					}
				}
			})
			s, root := setup(t)
			before := stateHash(t, s)
			result := s.install(archive, before)
			if result.OK || result.Published {
				t.Fatal("bad package installed", result)
			}
			if stateHash(t, s) != before {
				t.Fatal("state changed on refusal")
			}
			entries, _ := os.ReadDir(filepath.Join(root, "releases"))
			if len(entries) != 0 {
				t.Fatal("bad archive wrote staging")
			}
		})
	}
}
func TestArchiveCallbackStillHashesUnreadBody(t *testing.T) {
	file, e := os.Open(fixture(t, "partial", nil))
	if e != nil {
		t.Fatal(e)
	}
	defer file.Close()
	if _, e = readPackage(file, func(_ artifact, r io.Reader) error { var b [1]byte; _, err := r.Read(b[:]); return err }); e != nil {
		t.Fatal("partial callback lost hash", e)
	}
}
func TestSchemaDuplicateNullMissingAndTrailerRejected(t *testing.T) {
	archive := fixture(t, "schema", nil)
	f, _ := os.Open(archive)
	pkg, e := readPackage(f, nil)
	f.Close()
	if e != nil {
		t.Fatal(e)
	}
	for _, raw := range [][]byte{bytes.Replace(pkg.Raw, []byte(`"startupEnabled":false`), []byte(`"startupEnabled":null`), 1), bytes.Replace(pkg.Raw, []byte(`"startupEnabled":false,`), nil, 1), append([]byte(`{"schema":1,`), pkg.Raw[1:]...)} {
		if _, e = parseManifest(raw); e == nil {
			t.Fatal("bad schema accepted")
		}
	}
	file, _ := os.OpenFile(archive, os.O_WRONLY|os.O_APPEND, 0)
	file.Write([]byte("untrusted-trailer"))
	file.Close()
	f, _ = os.Open(archive)
	defer f.Close()
	if _, e = readPackage(f, nil); e == nil {
		t.Fatal("nonzero trailing data accepted")
	}
}
func TestStateCASAndDriftPreventOverwrite(t *testing.T) {
	s, root := setup(t)
	initial := stateHash(t, s)
	a := installFixture(t, s, "one")
	if r := s.install(fixture(t, "two", nil), initial); r.OK || r.Published {
		t.Fatal("stale state installed")
	}
	client := filepath.Join(root, "releases", a.State.Current, "client")
	os.Chmod(client, 0600)
	os.WriteFile(client, []byte("foreign"), 0600)
	os.Chmod(client, 0555)
	before := stateHash(t, s)
	if r := s.rollback(before); r.OK || r.Published {
		t.Fatal("drifted release rollback")
	}
	if stateHash(t, s) != before {
		t.Fatal("drift failure overwrote state")
	}
}

func TestCapacityReserveRefusesBeforeWritingRelease(t *testing.T) {
	s, root := setup(t)
	s.available = func() (uint64, error) { return 32 << 20, nil }
	before := stateHash(t, s)
	result := s.install(fixture(t, "too-large", nil), before)
	if result.OK || result.Published || !strings.Contains(result.Error, "32MiB") {
		t.Fatal("reserve not enforced", result)
	}
	entries, e := os.ReadDir(filepath.Join(root, "releases"))
	if e != nil || len(entries) != 0 || stateHash(t, s) != before {
		t.Fatal("capacity refusal wrote state/files")
	}
}
func TestLockNamespaceAndInitializationRefusals(t *testing.T) {
	s, root := setup(t)
	if _, e := openStore(root); e == nil {
		t.Fatal("second installer acquired lock")
	}
	if initialize(root) == nil {
		t.Fatal("existing root adopted")
	}
	for _, p := range []string{"/", "/tmp", "/var/local", "/APPS", root + "/../other"} {
		if validateRootPath(p, false) == nil {
			t.Fatal("shared/noncanonical root accepted", p)
		}
	}
	old := filepath.Join(root, "releases-old")
	if e := os.Rename(filepath.Join(root, "releases"), old); e != nil {
		t.Fatal(e)
	}
	os.Mkdir(filepath.Join(root, "releases"), 0755)
	if s.checkRoot() == nil {
		t.Fatal("release parent replacement ignored")
	}
}
func TestRestrictiveUmaskDoesNotCorruptInitialization(t *testing.T) {
	previous := syscall.Umask(0077)
	defer syscall.Umask(previous)
	_, _ = setup(t)
}
func TestCommitFailuresRequireExplicitReconciliation(t *testing.T) {
	for _, point := range []string{"before-journal", "after-journal", "before-rename", "after-rename", "after-state-sync"} {
		t.Run(point, func(t *testing.T) {
			s, _ := setup(t)
			a := installFixture(t, s, "one")
			s.fault = func(p string) error {
				if p == point {
					return errors.New("injected interruption")
				}
				return nil
			}
			result := s.install(fixture(t, "two", nil), a.StateSHA)
			if result.OK {
				t.Fatal("interruption accepted")
			}
			published := point == "after-rename" || point == "after-state-sync"
			if result.Published != published {
				t.Fatal("publication status", result)
			}
			report, e := s.inspect()
			if e != nil {
				t.Fatal(e)
			}
			if point != "before-journal" {
				if !result.Uncertain {
					t.Fatal("pending uncertainty omitted")
				}
				if r := s.rollback(stateHash(t, s)); r.OK {
					t.Fatal("pending operation overwritten")
				}
				if r := s.reconcile(strings.Repeat("0", 64)); r.OK {
					t.Fatal("wrong reconciliation hash accepted")
				}
				s.fault = nil
				r := s.reconcile(report["pendingSHA"].(string))
				if !r.OK || r.Published != published {
					t.Fatal("reconciliation", r)
				}
			}
		})
	}
}
func TestCrashHelper(t *testing.T) {
	if os.Getenv("ARCGLASS_RELEASE_CRASH") != "1" {
		return
	}
	s, e := openStore(os.Getenv("ARCGLASS_RELEASE_ROOT"))
	if e != nil {
		os.Exit(91)
	}
	s.fault = func(p string) error {
		if p == os.Getenv("ARCGLASS_RELEASE_POINT") {
			os.Exit(77)
		}
		return nil
	}
	_, sha, e := s.state()
	if e != nil {
		os.Exit(92)
	}
	s.install(os.Getenv("ARCGLASS_RELEASE_ARCHIVE"), sha)
	os.Exit(93)
}
func TestActualProcessDeathPreservesRecoverableSelection(t *testing.T) {
	for _, point := range []string{"after-journal", "before-rename", "after-rename", "after-state-sync"} {
		t.Run(point, func(t *testing.T) {
			s, root := setup(t)
			first := installFixture(t, s, "first")
			s.close()
			archive := fixture(t, "second", nil)
			exe, e := os.Executable()
			if e != nil {
				t.Fatal(e)
			}
			child := exec.Command(exe, "-test.run=^TestCrashHelper$")
			child.Env = append(os.Environ(), "ARCGLASS_RELEASE_CRASH=1", "ARCGLASS_RELEASE_ROOT="+root, "ARCGLASS_RELEASE_ARCHIVE="+archive, "ARCGLASS_RELEASE_POINT="+point)
			if e = child.Run(); e == nil {
				t.Fatal("child did not stop")
			}
			exit, ok := e.(*exec.ExitError)
			if !ok || exit.ExitCode() != 77 {
				t.Fatal("wrong child outcome", e)
			}
			recovered, e := openStore(root)
			if e != nil {
				t.Fatal(e)
			}
			defer recovered.close()
			report, e := recovered.inspect()
			if e != nil {
				t.Fatal(e)
			}
			published := point == "after-rename" || point == "after-state-sync"
			state := report["state"].(selection)
			if (state.Current != first.State.Current) != published {
				t.Fatal("wrong selected state after death")
			}
			outcome := recovered.reconcile(report["pendingSHA"].(string))
			if !outcome.OK || outcome.Published != published {
				t.Fatal("crash reconciliation", outcome)
			}
		})
	}
}
func TestUnknownContentLinksAndCLIActivationRefused(t *testing.T) {
	s, root := setup(t)
	a := installFixture(t, s, "one")
	entry := filepath.Join(root, "releases", a.State.Current, "client")
	alias := filepath.Join(scratch(t), "alias")
	if e := os.Link(entry, alias); e != nil {
		t.Fatal(e)
	}
	if s.validateRelease(a.State.Current) == nil {
		t.Fatal("hardlinked executable accepted")
	}
	var out bytes.Buffer
	if command([]string{"start", "--root", root}, &out) == 0 {
		t.Fatal("runtime activation exposed")
	}
	out.Reset()
	if command([]string{"inspect", "--root", root, "--archive", "unused"}, &out) == 0 {
		t.Fatal("irrelevant CLI flag accepted")
	}
}

func TestCredentialsAndVendorFilesCannotHideInsideAssetPack(t *testing.T) {
	for _, name := range []string{"pack/tokens.json", "pack/vidaa_key.pem", "pack/libvendor.so", "pack/wall-fixture/unknown.js", "pack/wall-fixture/keys.json"} {
		if allowedName(name) {
			t.Fatal("nonasset allowed", name)
		}
	}
}
