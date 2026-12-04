package main

import (
	"bytes"
	"context"
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/rand"
	"crypto/x509"
	"encoding/json"
	"encoding/pem"
	"errors"
	"flag"
	"fmt"
	"math/big"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"sync"
	"testing"
	"time"
)

func credentialFixture(t *testing.T) string {
	t.Helper()
	dir, err := filepath.EvalSymlinks(t.TempDir())
	if err != nil {
		t.Fatal(err)
	}
	if err = os.Chmod(dir, 0700); err != nil {
		t.Fatal(err)
	}
	key, err := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
	if err != nil {
		t.Fatal(err)
	}
	template := &x509.Certificate{SerialNumber: big.NewInt(1), NotBefore: time.Unix(0, 0), NotAfter: time.Unix(2000000000, 0)}
	der, err := x509.CreateCertificate(rand.Reader, template, template, &key.PublicKey, key)
	if err != nil {
		t.Fatal(err)
	}
	private, err := x509.MarshalPKCS8PrivateKey(key)
	if err != nil {
		t.Fatal(err)
	}
	files := map[string][]byte{
		"tokens.json":    []byte(`{"_client_id":"fixture-client","_username":"fixture-user","accesstoken":"fixture-token","vendor-extra":{"preserved":true}}`),
		"vidaa_cert.pem": pem.EncodeToMemory(&pem.Block{Type: "CERTIFICATE", Bytes: der}),
		"vidaa_key.pem":  pem.EncodeToMemory(&pem.Block{Type: "PRIVATE KEY", Bytes: private}),
	}
	for name, raw := range files {
		if err = os.WriteFile(filepath.Join(dir, name), raw, 0600); err != nil {
			t.Fatal(err)
		}
	}
	return dir
}

func TestPrivateCredentialsLoadLockRefreshAndClose(t *testing.T) {
	dir := credentialFixture(t)
	s, tokens, config, err := openPrivateCredentialStore(dir, nil)
	if err != nil {
		t.Fatal(err)
	}
	defer s.Close()
	if len(config.Certificates) != 1 || str(tokens, "_client_id") != "fixture-client" {
		t.Fatal("credentials not loaded")
	}
	if other, _, _, e := openPrivateCredentialStore(dir, nil); e == nil {
		other.Close()
		t.Fatal("duplicate store acquired lock")
	}
	tokens["accesstoken"] = "fixture-refreshed"
	if published, e := s.SaveTokens(tokens); !published || e != nil {
		t.Fatal("refresh", published, e)
	}
	raw, e := os.ReadFile(filepath.Join(dir, "tokens.json"))
	if e != nil {
		t.Fatal(e)
	}
	var got Tokens
	if json.Unmarshal(raw, &got) != nil || str(got, "accesstoken") != "fixture-refreshed" || got["vendor-extra"].(map[string]any)["preserved"] != true {
		t.Fatal("token fields lost")
	}
	info, e := os.Stat(filepath.Join(dir, "tokens.json"))
	if e != nil || info.Mode().Perm() != 0600 {
		t.Fatal("published permissions")
	}
	entries, e := os.ReadDir(dir)
	if e != nil || len(entries) != 4 {
		t.Fatal("staging entries retained", e)
	}
	if s.Close() != nil || s.Close() != nil {
		t.Fatal("idempotent close")
	}
	if published, e := s.SaveTokens(tokens); published || e == nil {
		t.Fatal("closed store wrote")
	}
	other, _, _, e := openPrivateCredentialStore(dir, nil)
	if e != nil {
		t.Fatal("lock not released", e)
	}
	other.Close()
}

func TestPrivateCredentialsRejectSymlinksAndHardlinks(t *testing.T) {
	for _, name := range []string{"tokens.json", "vidaa_cert.pem", "vidaa_key.pem", "control.lock"} {
		for _, kind := range []string{"symlink", "hardlink"} {
			t.Run(name+kind, func(t *testing.T) {
				dir := credentialFixture(t)
				path := filepath.Join(dir, name)
				if name == "control.lock" {
					if err := os.WriteFile(path, nil, 0600); err != nil {
						t.Fatal(err)
					}
				}
				backup := path + ".fixture-original"
				if err := os.Rename(path, backup); err != nil {
					t.Fatal(err)
				}
				var err error
				if kind == "symlink" {
					err = os.Symlink(backup, path)
				} else {
					err = os.Link(backup, path)
				}
				if err != nil {
					t.Fatal(err)
				}
				if s, _, _, e := openPrivateCredentialStore(dir, nil); e == nil {
					s.Close()
					t.Fatal("linked credential accepted")
				}
			})
		}
	}
}

func TestPrivateCredentialsRejectPermissionsBudgetAndMalformedData(t *testing.T) {
	for _, mutation := range []string{"directory-permissions", "token-permissions", "cert-permissions", "token-budget", "cert-budget", "invalid-json", "missing-pair", "invalid-cert", "invalid-key", "nonempty-lock"} {
		t.Run(mutation, func(t *testing.T) {
			dir := credentialFixture(t)
			switch mutation {
			case "directory-permissions":
				os.Chmod(dir, 0755)
			case "token-permissions":
				os.Chmod(filepath.Join(dir, "tokens.json"), 0644)
			case "cert-permissions":
				os.Chmod(filepath.Join(dir, "vidaa_cert.pem"), 0644)
			case "token-budget":
				os.WriteFile(filepath.Join(dir, "tokens.json"), []byte(strings.Repeat("x", credentialLimit+1)), 0600)
			case "cert-budget":
				os.WriteFile(filepath.Join(dir, "vidaa_cert.pem"), []byte(strings.Repeat("x", credentialLimit+1)), 0600)
			case "invalid-json":
				os.WriteFile(filepath.Join(dir, "tokens.json"), []byte(`fixture-secret-content`), 0600)
			case "missing-pair":
				os.WriteFile(filepath.Join(dir, "tokens.json"), []byte(`{"_client_id":"fixture-secret-content"}`), 0600)
			case "invalid-cert":
				os.WriteFile(filepath.Join(dir, "vidaa_cert.pem"), []byte(`fixture-secret-content`), 0600)
			case "invalid-key":
				os.WriteFile(filepath.Join(dir, "vidaa_key.pem"), []byte(`fixture-secret-content`), 0600)
			case "nonempty-lock":
				os.WriteFile(filepath.Join(dir, "control.lock"), []byte("not-our-empty-lock"), 0600)
			}
			if s, _, _, err := openPrivateCredentialStore(dir, nil); err == nil {
				s.Close()
				t.Fatal("invalid credential family accepted")
			} else if strings.Contains(err.Error(), "fixture-secret-content") {
				t.Fatal("credential contents leaked")
			}
		})
	}
}

func TestPrivateCredentialsRejectAssetOverlapAndDirectoryAliases(t *testing.T) {
	dir := credentialFixture(t)
	for _, roots := range [][]string{{dir}, {filepath.Dir(dir)}, {"/"}, {"relative"}} {
		if s, _, _, e := openPrivateCredentialStore(dir, roots); e == nil {
			s.Close()
			t.Fatal("overlapping assets accepted", roots)
		}
	}
	alias := filepath.Join(filepath.Dir(dir), filepath.Base(dir)+"-alias")
	if err := os.Symlink(dir, alias); err != nil {
		t.Fatal(err)
	}
	defer os.Remove(alias)
	if s, _, _, e := openPrivateCredentialStore(alias, nil); e == nil {
		s.Close()
		t.Fatal("credential directory symlink accepted")
	}
}

func TestPrivateCredentialsRefuseForeignTokenUpdateAndPairingChange(t *testing.T) {
	for _, mutation := range []string{"client", "user", "empty-access", "same-inode-change", "replacement", "unserializable", "budget"} {
		t.Run(mutation, func(t *testing.T) {
			dir := credentialFixture(t)
			s, tokens, _, err := openPrivateCredentialStore(dir, nil)
			if err != nil {
				t.Fatal(err)
			}
			defer s.Close()
			switch mutation {
			case "client":
				tokens["_client_id"] = "another"
			case "user":
				tokens["_username"] = "another"
			case "empty-access":
				tokens["accesstoken"] = ""
			case "same-inode-change":
				os.WriteFile(filepath.Join(dir, "tokens.json"), []byte("foreign update"), 0600)
			case "replacement":
				os.Rename(filepath.Join(dir, "tokens.json"), filepath.Join(dir, "old.json"))
				os.WriteFile(filepath.Join(dir, "tokens.json"), []byte("foreign replacement"), 0600)
			case "unserializable":
				tokens["bad"] = make(chan int)
			case "budget":
				tokens["large"] = strings.Repeat("x", credentialLimit)
			}
			before, e := os.ReadFile(filepath.Join(dir, "tokens.json"))
			if e != nil {
				t.Fatal(e)
			}
			if published, e := s.SaveTokens(tokens); published || e == nil {
				t.Fatal("unsafe token publication accepted")
			}
			after, e := os.ReadFile(filepath.Join(dir, "tokens.json"))
			if e != nil || string(before) != string(after) {
				t.Fatal("foreign credentials overwritten")
			}
		})
	}
}

func TestPrivateCredentialsRefuseReplacedNamespaceOrLock(t *testing.T) {
	for _, mutation := range []string{"directory", "lock"} {
		t.Run(mutation, func(t *testing.T) {
			dir := credentialFixture(t)
			s, tokens, _, err := openPrivateCredentialStore(dir, nil)
			if err != nil {
				t.Fatal(err)
			}
			defer s.Close()
			if mutation == "lock" {
				os.Rename(filepath.Join(dir, "control.lock"), filepath.Join(dir, "old.lock"))
				os.WriteFile(filepath.Join(dir, "control.lock"), nil, 0600)
			} else {
				old := dir + "-moved"
				if err = os.Rename(dir, old); err != nil {
					t.Fatal(err)
				}
				defer os.RemoveAll(old)
				if err = os.Mkdir(dir, 0700); err != nil {
					t.Fatal(err)
				}
				os.WriteFile(filepath.Join(dir, "tokens.json"), []byte("foreign namespace"), 0600)
			}
			if published, e := s.SaveTokens(tokens); published || e == nil {
				t.Fatal("changed namespace accepted")
			}
		})
	}
}

func TestPrivateCredentialsConcurrentRefreshAndClose(t *testing.T) {
	dir := credentialFixture(t)
	s, tokens, _, err := openPrivateCredentialStore(dir, nil)
	if err != nil {
		t.Fatal(err)
	}
	var wg sync.WaitGroup
	for i := 0; i < 8; i++ {
		wg.Add(1)
		go func() { defer wg.Done(); _, _ = s.SaveTokens(tokens) }()
	}
	wg.Add(1)
	go func() { defer wg.Done(); _ = s.Close() }()
	wg.Wait()
	_ = s.Close()
	info, err := os.Lstat(filepath.Join(dir, "tokens.json"))
	if err != nil || info.Mode().Perm() != 0600 {
		t.Fatal("concurrent file damaged")
	}
}

func TestPrivateCredentialsSealStagingBeforePublication(t *testing.T) {
	for _, mutation := range []string{"replacement", "same-inode-change", "hardlink"} {
		t.Run(mutation, func(t *testing.T) {
			dir := credentialFixture(t)
			s, tokens, _, err := openPrivateCredentialStore(dir, nil)
			if err != nil {
				t.Fatal(err)
			}
			defer s.Close()
			raw, err := json.Marshal(tokens)
			if err != nil {
				t.Fatal(err)
			}
			name := filepath.Join(dir, ".tokens-local-fixture")
			if err = os.WriteFile(name, raw, 0600); err != nil {
				t.Fatal(err)
			}
			info, err := os.Lstat(name)
			if err != nil {
				t.Fatal(err)
			}
			id, err := privateCredentialFile(info, credentialLimit)
			if err != nil {
				t.Fatal(err)
			}
			switch mutation {
			case "replacement":
				os.Rename(name, name+"-original")
				os.WriteFile(name, raw, 0600)
			case "same-inode-change":
				os.WriteFile(name, []byte("foreign staging"), 0600)
			case "hardlink":
				os.Link(name, name+"-alias")
			}
			before, _ := os.ReadFile(filepath.Join(dir, "tokens.json"))
			if published, e := s.publishStagedToken(name, id, raw); published || e == nil {
				t.Fatal("changed staging published")
			}
			after, _ := os.ReadFile(filepath.Join(dir, "tokens.json"))
			if string(before) != string(after) {
				t.Fatal("original token overwritten")
			}
			if _, e := os.Lstat(name); e != nil {
				t.Fatal("uncertain staging removed")
			}
		})
	}
}

func TestPrivateCredentialsUncertainCommitBlocksFurtherWrites(t *testing.T) {
	dir := credentialFixture(t)
	s, tokens, _, err := openPrivateCredentialStore(dir, nil)
	if err != nil {
		t.Fatal(err)
	}
	defer s.Close()
	s.syncDirectory = func() error { return errors.New("fixture directory sync failure") }
	tokens["accesstoken"] = "published-fixture"
	if published, e := s.SaveTokens(tokens); !published || e == nil || !s.uncertain {
		t.Fatal("uncertain publication not reported")
	}
	before, _ := os.ReadFile(filepath.Join(dir, "tokens.json"))
	tokens["accesstoken"] = "must-not-retry"
	if published, e := s.SaveTokens(tokens); published || e == nil {
		t.Fatal("uncertain publication retried")
	}
	after, _ := os.ReadFile(filepath.Join(dir, "tokens.json"))
	if string(before) != string(after) {
		t.Fatal("uncertain commit overwritten")
	}
	s.Close()
	reopened, readback, _, err := openPrivateCredentialStore(dir, nil)
	if err != nil {
		t.Fatal("explicit reopen failed", err)
	}
	defer reopened.Close()
	if str(readback, "accesstoken") != "published-fixture" {
		t.Fatal("published state not reconciled")
	}
}

func TestPrivateCredentialsPartialUpdatePreservesUnknownFields(t *testing.T) {
	dir := credentialFixture(t)
	s, _, _, err := openPrivateCredentialStore(dir, nil)
	if err != nil {
		t.Fatal(err)
	}
	defer s.Close()
	patch := Tokens{"_client_id": "fixture-client", "_username": "fixture-user", "accesstoken": "new-fixture"}
	if published, e := s.SaveTokens(patch); !published || e != nil {
		t.Fatal("partial refresh", e)
	}
	raw, err := os.ReadFile(filepath.Join(dir, "tokens.json"))
	if err != nil {
		t.Fatal(err)
	}
	var got Tokens
	if json.Unmarshal(raw, &got) != nil || got["vendor-extra"].(map[string]any)["preserved"] != true {
		t.Fatal("unknown vendor fields dropped")
	}
}

func TestPrivateCredentialsMaintenanceCheckDoesNotExposeOrModifyTokens(t *testing.T) {
	dir := credentialFixture(t)
	before, err := os.ReadFile(filepath.Join(dir, "tokens.json"))
	if err != nil {
		t.Fatal(err)
	}
	var output bytes.Buffer
	if err = checkPrivateCredentialDirectory(dir, "", &output); err != nil {
		t.Fatal(err)
	}
	var report map[string]any
	if json.Unmarshal(output.Bytes(), &report) != nil || report["ok"] != true || report["networkUsed"] != false {
		t.Fatal("invalid maintenance result")
	}
	if strings.Contains(output.String(), "fixture-token") || strings.Contains(output.String(), "fixture-user") {
		t.Fatal("maintenance output exposes credentials")
	}
	after, _ := os.ReadFile(filepath.Join(dir, "tokens.json"))
	if !bytes.Equal(before, after) {
		t.Fatal("maintenance changed tokens")
	}
	s, _, _, err := openPrivateCredentialStore(dir, nil)
	if err != nil {
		t.Fatal("maintenance retained lock", err)
	}
	s.Close()
	output.Reset()
	if checkPrivateCredentialDirectory("", "", &output) == nil || output.Len() != 0 {
		t.Fatal("missing namespace reported success")
	}
}

func TestPrivateCredentialsMaintenanceCannotStartAService(t *testing.T) {
	if validateCredentialCheckFlagNames([]string{"check-private-credentials", "keys", "assets"}) != nil {
		t.Fatal("maintenance flags refused")
	}
	for _, name := range []string{"addr", "mqtt", "config", "home-record", "allow-origin", "version", "lease", "refresh-tokens", "allow-native-preview"} {
		if validateCredentialCheckFlagNames([]string{"check-private-credentials", "keys", name}) == nil {
			t.Fatal("inert service flag silently accepted", name)
		}
	}
	if validateCredentialCheckOptions(0, false, false, false, false, "", -1, 0, "", "") != nil {
		t.Fatal("default check refused")
	}
	for i := 0; i < 10; i++ {
		lease := 0
		refresh, preview, returning, retained := false, false, false, false
		dir := ""
		uid := int64(-1)
		pid := 0
		app, apps := "", ""
		switch i {
		case 0:
			lease = 1
		case 1:
			refresh = true
		case 2:
			preview = true
		case 3:
			returning = true
		case 4:
			retained = true
		case 5:
			dir = "/tmp/fixture"
		case 6:
			uid = 65534
		case 7:
			pid = 123
		case 8:
			app = "fixture"
		case 9:
			apps = "fixture"
		}
		if validateCredentialCheckOptions(lease, refresh, preview, returning, retained, dir, uid, pid, app, apps) == nil {
			t.Fatal("mixed service options accepted", i)
		}
	}
}

func TestPrivateCredentialsMaintenanceCLIHelper(t *testing.T) {
	if os.Getenv("ARCGLASS_CREDENTIAL_TEST_HELPER") != "1" {
		return
	}
	for i, arg := range os.Args {
		if arg == "--" {
			os.Args = append([]string{"arcglass-control"}, os.Args[i+1:]...)
			break
		}
	}
	flag.CommandLine = flag.NewFlagSet("arcglass-control", flag.ContinueOnError)
	if err := run(); err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(2)
	}
	os.Exit(0)
}

func TestPrivateCredentialsMaintenanceRealCLI(t *testing.T) {
	dir := credentialFixture(t)
	executable, err := os.Executable()
	if err != nil {
		t.Fatal(err)
	}
	for _, extra := range [][]string{nil, {"-mqtt", "127.0.0.1:1"}, {"-addr", "127.0.0.1:1"}, {"-lease", "120"}, {"-version"}} {
		ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
		args := []string{"-test.run=^TestPrivateCredentialsMaintenanceCLIHelper$", "--", "-check-private-credentials", "-keys", dir}
		command := exec.CommandContext(ctx, executable, append(args, extra...)...)
		command.Env = append(os.Environ(), "ARCGLASS_CREDENTIAL_TEST_HELPER=1")
		var stdout, stderr bytes.Buffer
		command.Stdout = &stdout
		command.Stderr = &stderr
		err = command.Run()
		cancel()
		if len(extra) == 0 {
			if err != nil {
				t.Fatal("maintenance CLI failed", stderr.String())
			}
			var report map[string]any
			if json.Unmarshal(stdout.Bytes(), &report) != nil || report["ok"] != true || report["networkUsed"] != false {
				t.Fatal("maintenance CLI did not return safe report")
			}
		} else if err == nil || stdout.Len() != 0 || !strings.Contains(stderr.String(), "accepts only keys") {
			t.Fatal("CLI mixed service/check flags", extra, err, stdout.String(), stderr.String())
		}
	}
}
