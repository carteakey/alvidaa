package main

import (
	"bufio"
	"bytes"
	"context"
	"crypto/tls"
	"encoding/json"
	"errors"
	"io"
	"net"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"sync/atomic"
	"testing"
	"time"
)

func strictFixture(t *testing.T) (*controlCredentials, *Bridge) {
	t.Helper()
	dir := credentialFixture(t)
	credentials, err := acquireControlCredentials(dir, "", true)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { _ = credentials.Close() })
	b := NewBridge("injected-no-network", 0, credentials.tls, dir, credentials.path, "")
	b.credentialStore = credentials.store
	return credentials, b
}

func waitBridge(t *testing.T, b *Bridge) {
	t.Helper()
	select {
	case <-b.done:
	case <-time.After(4 * time.Second):
		t.Fatal("bridge did not join")
	}
}

func TestPrivateStartupKeepsOneLockThroughBridgeTeardown(t *testing.T) {
	credentials, b := strictFixture(t)
	var dials atomic.Int32
	connected := make(chan struct{})
	brokerDone := make(chan struct{})
	b.clientFactory = func(addr string, config *tls.Config, id, user, pass string) *Client {
		c := NewClient(addr, config, id, user, pass)
		c.dialContext = func(context.Context) (net.Conn, error) {
			dials.Add(1)
			client, server := net.Pipe()
			go func() {
				defer close(brokerDone)
				defer server.Close()
				reader := bufio.NewReader(server)
				if _, _, err := readPacket(reader); err != nil {
					return
				}
				if _, err := server.Write([]byte{0x20, 2, 0, 0}); err != nil {
					return
				}
				close(connected)
				for {
					if _, _, err := readPacket(reader); err != nil {
						return
					}
				}
			}()
			return client, nil
		}
		return c
	}
	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	if err := b.Start(ctx); err != nil {
		t.Fatal(err)
	}
	select {
	case <-connected:
	case <-time.After(3 * time.Second):
		t.Fatal("mock session missing")
	}
	if other, err := acquireControlCredentials(credentials.root, "", true); err == nil {
		other.Close()
		t.Fatal("second credential owner admitted")
	}
	cancel()
	waitBridge(t, b)
	<-brokerDone
	if dials.Load() != 1 {
		t.Fatal("unexpected connection count")
	}
	if other, err := acquireControlCredentials(credentials.root, "", true); err == nil {
		other.Close()
		t.Fatal("lock released before service owner teardown")
	}
	if err := credentials.Close(); err != nil {
		t.Fatal(err)
	}
	other, err := acquireControlCredentials(credentials.root, "", true)
	if err != nil {
		t.Fatal("lock not released after owner close", err)
	}
	other.Close()
}

func TestPrivateStartupRefusesChangedOrClosedSnapshotBeforeClientCreation(t *testing.T) {
	for _, mutation := range []string{"foreign-token", "foreign-cert", "foreign-key", "closed-store", "closed-lock", "uncertain"} {
		t.Run(mutation, func(t *testing.T) {
			credentials, b := strictFixture(t)
			var clients atomic.Int32
			b.clientFactory = func(string, *tls.Config, string, string, string) *Client {
				clients.Add(1)
				return NewClient("", nil, "", "", "")
			}
			switch mutation {
			case "foreign-token":
				os.WriteFile(credentials.path, []byte("foreign token bytes"), 0600)
			case "foreign-cert":
				os.WriteFile(filepath.Join(credentials.root, "vidaa_cert.pem"), []byte("revoked-certificate"), 0600)
			case "foreign-key":
				os.WriteFile(filepath.Join(credentials.root, "vidaa_key.pem"), []byte("revoked-key"), 0600)
			case "closed-store":
				credentials.Close()
			case "closed-lock":
				credentials.store.lock.Close()
			case "uncertain":
				credentials.store.uncertain = true
			}
			if err := b.Start(context.Background()); err == nil {
				t.Fatal("invalid strict startup accepted")
			}
			waitBridge(t, b)
			if clients.Load() != 0 {
				t.Fatal("client created before credential validation")
			}
			select {
			case err := <-b.credentialFailed:
				if strings.Contains(err.Error(), "foreign token bytes") {
					t.Fatal("credential content leaked")
				}
			default:
				t.Fatal("private failure not reported")
			}
		})
	}
}

func TestPrivateReconnectRevalidatesBeforeAnySecondDial(t *testing.T) {
	credentials, b := strictFixture(t)
	var dials atomic.Int32
	connected := make(chan struct{})
	disconnect := make(chan struct{})
	brokerDone := make(chan struct{})
	b.clientFactory = func(addr string, config *tls.Config, id, user, pass string) *Client {
		c := NewClient(addr, config, id, user, pass)
		c.dialContext = func(context.Context) (net.Conn, error) {
			if dials.Add(1) != 1 {
				return nil, errors.New("unexpected second dial")
			}
			client, server := net.Pipe()
			go func() {
				defer close(brokerDone)
				defer server.Close()
				reader := bufio.NewReader(server)
				if _, _, err := readPacket(reader); err != nil {
					return
				}
				if _, err := server.Write([]byte{0x20, 2, 0, 0}); err != nil {
					return
				}
				close(connected)
				go func() { <-disconnect; server.Close() }()
				for {
					if _, _, err := readPacket(reader); err != nil {
						return
					}
				}
			}()
			return client, nil
		}
		return c
	}
	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	if err := b.Start(ctx); err != nil {
		t.Fatal(err)
	}
	select {
	case <-connected:
	case <-time.After(3 * time.Second):
		t.Fatal("initial session missing")
	}
	if err := os.WriteFile(credentials.path, []byte("foreign reconnect tokens"), 0600); err != nil {
		t.Fatal(err)
	}
	close(disconnect)
	waitBridge(t, b)
	<-brokerDone
	if dials.Load() != 1 {
		t.Fatal("invalid credentials caused a reconnect dial")
	}
	select {
	case <-b.credentialFailed:
	default:
		t.Fatal("credential revocation not reported")
	}
}

func TestPrivateStartupAliasesAndLegacyModeRemainExplicit(t *testing.T) {
	dir := credentialFixture(t)
	alias := dir + "-alias"
	if err := os.Symlink(dir, alias); err != nil {
		t.Fatal(err)
	}
	defer os.Remove(alias)
	if c, err := acquireControlCredentials(alias, "", true); err == nil {
		c.Close()
		t.Fatal("strict credential alias resolved away")
	}
	legacy, err := acquireControlCredentials(alias, "", false)
	if err != nil {
		t.Fatal("legacy path changed", err)
	}
	defer legacy.Close()
	if legacy.store != nil || legacy.lock == nil {
		t.Fatal("legacy mode implicitly enabled strict store")
	}
	legacy.Close()
	if c, err := acquireControlCredentials(dir, dir, true); err == nil {
		c.Close()
		t.Fatal("HTTP asset overlap accepted")
	}
	if c, err := acquireControlCredentials(dir, "relative-assets", true); err == nil {
		c.Close()
		t.Fatal("strict relative asset root accepted")
	}
}

func refreshFixture(t *testing.T) (*controlCredentials, *Bridge, *atomic.Int32, <-chan struct{}) {
	t.Helper()
	dir := credentialFixture(t)
	raw, err := os.ReadFile(filepath.Join(dir, "tokens.json"))
	if err != nil {
		t.Fatal(err)
	}
	var tokens Tokens
	if json.Unmarshal(raw, &tokens) != nil {
		t.Fatal("tokens fixture")
	}
	tokens["refreshtoken"] = "fixture-refresh"
	raw, _ = json.Marshal(tokens)
	if err = os.WriteFile(filepath.Join(dir, "tokens.json"), raw, 0600); err != nil {
		t.Fatal(err)
	}
	credentials, err := acquireControlCredentials(dir, "", true)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { credentials.Close() })
	b := NewBridge("injected", 0, credentials.tls, dir, credentials.path, "")
	b.credentialStore = credentials.store
	dials := new(atomic.Int32)
	done := make(chan struct{})
	b.clientFactory = func(addr string, config *tls.Config, id, user, pass string) *Client {
		c := NewClient(addr, config, id, user, pass)
		c.dialContext = func(context.Context) (net.Conn, error) {
			dials.Add(1)
			client, server := net.Pipe()
			go func() {
				defer close(done)
				defer server.Close()
				reader := bufio.NewReader(server)
				if _, _, err := readPacket(reader); err != nil {
					return
				}
				if _, err := server.Write([]byte{0x20, 2, 0, 0}); err != nil {
					return
				}
				if _, _, err := readPacket(reader); err != nil {
					return
				}
				if _, _, err := readPacket(reader); err != nil {
					return
				}
				// A wrong-topic issuance must not update the strict snapshot.
				if _, err := server.Write(publishPacket("/unrelated", []byte(`{"accesstoken":"wrong-topic"}`))); err != nil {
					return
				}
				if _, err := server.Write(publishPacket("/remoteapp/mobile/fixture-client/platform_service/data/gettoken", []byte(`{"accesstoken":"issued-fixture","refreshtoken":"new-fixture-refresh"}`))); err != nil {
					return
				}
				io.Copy(io.Discard, server)
			}()
			return client, nil
		}
		return c
	}
	return credentials, b, dials, done
}

func TestPrivateRefreshPersistsThroughStoreAndJoinsBeforeReturn(t *testing.T) {
	credentials, b, dials, done := refreshFixture(t)
	ctx, cancel := context.WithTimeout(context.Background(), 3*time.Second)
	defer cancel()
	if err := b.refreshTokens(ctx); err != nil {
		t.Fatal(err)
	}
	select {
	case <-done:
	case <-time.After(time.Second):
		t.Fatal("refresh session outlived operation")
	}
	if dials.Load() != 1 {
		t.Fatal("refresh redialed")
	}
	tokens, err := credentials.store.Snapshot()
	if err != nil || str(tokens, "accesstoken") != "issued-fixture" || str(tokens, "refreshtoken") != "new-fixture-refresh" {
		t.Fatal("strict refresh did not persist", err)
	}
	if tokens["vendor-extra"].(map[string]any)["preserved"] != true {
		t.Fatal("unknown token fields lost")
	}
}

func TestPrivateUncertainRefreshStopsFurtherAttempts(t *testing.T) {
	credentials, b, dials, done := refreshFixture(t)
	credentials.store.syncDirectory = func() error { return errors.New("injected durability failure") }
	ctx, cancel := context.WithTimeout(context.Background(), 3*time.Second)
	defer cancel()
	if err := b.refreshTokens(ctx); err == nil {
		t.Fatal("uncertain refresh reported success")
	}
	<-done
	if !credentials.store.uncertain || !b.credentialBroken.Load() {
		t.Fatal("uncertain refresh not latched")
	}
	if err := b.refreshTokens(ctx); err == nil {
		t.Fatal("uncertain refresh retried")
	}
	if dials.Load() != 1 {
		t.Fatal("uncertain refresh opened another session")
	}
	select {
	case <-b.credentialFailed:
	default:
		t.Fatal("fatal persistence failure not reported")
	}
}

func TestPrivateClientPreflightBlocksDialWithoutListener(t *testing.T) {
	var dials atomic.Int32
	c := NewClient("never-used", nil, "fixture", "", "")
	c.BeforeConnect = func() error { return errors.New("revoked") }
	c.dialContext = func(context.Context) (net.Conn, error) { dials.Add(1); return nil, errors.New("should never dial") }
	if c.once(context.Background()) || dials.Load() != 0 {
		t.Fatal("preflight failure dialed")
	}
	if c := NewClient("legacy", nil, "fixture", "", ""); c.BeforeConnect != nil {
		t.Fatal("default client gained credential hook")
	}
}

func TestPrivateStartupBrokerMustStayLoopback(t *testing.T) {
	for _, addr := range []string{"127.0.0.1:36669", "[::1]:36669"} {
		if err := validatePrivateBroker(addr); err != nil {
			t.Fatal(addr, err)
		}
	}
	for _, addr := range []string{"localhost:36669", "192.0.2.10:36669", "0.0.0.0:36669", "127.0.0.1:0", "127.0.0.1:65536", "127.0.0.1:bad", "bad"} {
		if validatePrivateBroker(addr) == nil {
			t.Fatal("remote/invalid broker accepted", addr)
		}
	}
}

func TestPrivateStartupRealCLIFencesBeforeAnyService(t *testing.T) {
	dir := credentialFixture(t)
	alias := dir + "-alias"
	if err := os.Symlink(dir, alias); err != nil {
		t.Fatal(err)
	}
	defer os.Remove(alias)
	executable, err := os.Executable()
	if err != nil {
		t.Fatal(err)
	}
	for _, scenario := range []struct {
		args    []string
		message string
	}{
		{[]string{"-private-credentials", "-keys", dir}, "explicit --lease"},
		{[]string{"-private-credentials", "-keys", dir, "-lease", "121"}, "explicit --lease"},
		{[]string{"-private-credentials", "-keys", dir, "-lease", "1", "-mqtt", "192.0.2.10:36669"}, "numeric loopback broker"},
		{[]string{"-private-credentials", "-keys", alias, "-lease", "1"}, "credential directory refused"},
		{[]string{"-private-credentials", "-keys", dir, "-lease", "1", "-assets", dir}, "overlap HTTP assets"},
		{[]string{"-check-private-credentials", "-private-credentials", "-keys", dir}, "accepts only keys"},
	} {
		ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
		args := append([]string{"-test.run=^TestPrivateCredentialsMaintenanceCLIHelper$", "--"}, scenario.args...)
		command := exec.CommandContext(ctx, executable, args...)
		command.Env = append(os.Environ(), "ARCGLASS_CREDENTIAL_TEST_HELPER=1")
		var stdout, stderr bytes.Buffer
		command.Stdout = &stdout
		command.Stderr = &stderr
		err := command.Run()
		cancel()
		if err == nil || stdout.Len() != 0 || !strings.Contains(stderr.String(), scenario.message) {
			t.Fatal("CLI prerequisite fence failed", scenario.args, err, stdout.String(), stderr.String())
		}
	}
}
