// Temporary, TV-local ArcGlass control host. No input, boot, or vendor UI writes.
package main

import (
	"context"
	"encoding/json"
	"errors"
	"flag"
	"fmt"
	"log"
	"net"
	"net/http"
	"os"
	"os/signal"
	"runtime/debug"
	"syscall"
	"time"
)

var version = "dev"

func main() {
	if err := run(); err != nil {
		log.Fatal(err)
	}
}
func run() (returnErr error) {
	if len(os.Args) > 1 && os.Args[1] == "--device-home" {
		return runHomeSession(os.Args[2:], os.Stdin, os.Stdout, true)
	}
	if len(os.Args) > 1 && os.Args[1] == "--panel-home" {
		return runPanelHome(os.Args[2:], os.Stdin, os.Stdout)
	}
	addr := flag.String("addr", "127.0.0.1:8770", "loopback HTTP listener")
	mqttAddr := flag.String("mqtt", "127.0.0.1:36669", "TV broker address")
	keys := flag.String("keys", "", "private credential directory, outside assets")
	assets := flag.String("assets", "", "optional local launcher assets")
	config := flag.String("config", "", "optional non-secret configuration")
	homeRecord := flag.String("home-record", "", "read-only ArcGlass registry snapshot supplied by the supervisor")
	lease := flag.Int("lease", 0, "explicit temporary lifetime, 1..120 seconds")
	refresh := flag.Bool("refresh-tokens", false, "explicitly permit paired-token refresh; disabled for initial probes")
	origin := flag.String("allow-origin", "http://127.0.0.1:8088", "exact launcher origin")
	showVersion := flag.Bool("version", false, "print version and exit")
	privateCredentials := flag.Bool("private-credentials", false, "use the protected TV-local credential store throughout this finite service lease")
	checkCredentials := flag.Bool("check-private-credentials", false, "validate an existing private credential directory and release its lock; no network or service startup")
	nativePreview := flag.Bool("allow-native-preview", false, "allow one fixed TV-local native preview launch within this temporary lease")
	nativePreviewReturn := flag.Bool("allow-native-preview-return", false, "allow one separately authorized controlled return with a fresh SDK nonce; not global HOME/app-exit routing")
	nativePreviewRetained := flag.Bool("allow-native-retained-host", false, "allow one controlled return to the initial input-host URL; requires both preview flags and app restriction")
	nativeDirectory := flag.String("native-dir", "", "opt-in native socket in an existing private directory; disabled by default")
	nativeUID := flag.Int64("native-peer-uid", -1, "explicit non-root renderer UID for native endpoint")
	nativePID := flag.Int("native-peer-pid", 0, "explicit renderer PID for native endpoint")
	nativeAppOnly := flag.String("native-app-only", "", "optional exact single-app restriction for a finite native trial; source/menu commands refused")
	nativeAppsOnly := flag.String("native-apps-only", "", "optional comma-separated finite trial allowlist of one to six exact app IDs; source/menu commands refused")
	webPack := flag.String("web-native-pack", "", "explicit sealed C/GLES browser pack for a finite TV-local web trial")
	webApp := flag.String("web-app-only", "", "exact installed application restriction for the finite native web trial")
	webSession := flag.String("web-session", "", "owned finite native web session")
	webOpen := flag.Bool("open-web-home", false, "open the owned registered ArcGlass app once after HTTP and broker readiness")
	webControlOnly := flag.Bool("web-control-only", false, "serve only an inert page while qualifying the finite local app/exit backend")
	webCaller := flag.Bool("web-native-caller", false, "one finite retained excursion using the source-pinned owned-caller native command")
	webStopOwned := flag.Bool("native-web-stop-owned-page", false, "isolated unprivileged normal stop of only the owned ArcGlass browser page")
	flag.Parse()
	if *webStopOwned {
		var names []string
		flag.Visit(func(f *flag.Flag) { names = append(names, f.Name) })
		if err := validateNativeSourceStopFlags(names); err != nil {
			return err
		}
		if err := prepareNativeWebProcess(); err != nil {
			return err
		}
		debug.SetMemoryLimit(16 << 20)
		ctx, cancel := context.WithTimeout(context.Background(), 2*time.Second)
		defer cancel()
		if err := newNativeSourceClient().command(ctx, nativeSourceStopOwned); err != nil {
			return err
		}
		return json.NewEncoder(os.Stdout).Encode(map[string]any{"ok": true, "status": "acknowledged", "owner": "arcglass-launcher"})
	}
	if *checkCredentials {
		var provided []string
		flag.Visit(func(f *flag.Flag) { provided = append(provided, f.Name) })
		if err := validateCredentialCheckFlagNames(provided); err != nil {
			return err
		}
	}
	if *showVersion {
		fmt.Println("arcglass-control", version)
		return nil
	}
	if *checkCredentials {
		if err := validateCredentialCheckOptions(*lease, *refresh, *nativePreview, *nativePreviewReturn, *nativePreviewRetained, *nativeDirectory, *nativeUID, *nativePID, *nativeAppOnly, *nativeAppsOnly); err != nil {
			return err
		}
		return checkPrivateCredentialDirectory(*keys, *assets, os.Stdout)
	}
	if *lease < 1 || *lease > 120 {
		return fmt.Errorf("an explicit --lease 1..120 is required; production startup is not enabled")
	}
	webEnabled := *webPack != "" || *webApp != "" || *webSession != "" || *webOpen || *webControlOnly || *webCaller
	if webEnabled {
		if err := nativeWebOptions(*webPack, *webApp, *webSession); err != nil {
			return err
		}
		if *addr != "127.0.0.1:8088" || *mqttAddr != "127.0.0.1:36669" || *origin != "http://127.0.0.1:8088" ||
			*assets != "" || *homeRecord == "" || *refresh || *privateCredentials || *nativePreview || *nativePreviewReturn ||
			*nativePreviewRetained || *nativeDirectory != "" || *nativeAppOnly != "" || *nativeAppsOnly != "" || (*webControlOnly && *webOpen && !*webCaller) {
			return fmt.Errorf("finite native web trial requires isolated loopback HTTP/broker, registry snapshot, no refresh or native display/IPC options")
		}
		if err := prepareNativeWebProcess(); err != nil {
			return err
		}
	}
	if *privateCredentials {
		if err := validatePrivateBroker(*mqttAddr); err != nil {
			return err
		}
	}
	nativeOptions := nativeServiceOptions{Directory: *nativeDirectory, UID: *nativeUID, PID: *nativePID}
	if err := nativeOptions.validate(); err != nil {
		return err
	}
	if nativeOptions.Directory != "" {
		if err := prepareNativeProcess(); err != nil {
			return err
		}
	}
	trialApps, err := nativeTrialApps(*nativeDirectory, *nativeAppOnly, *nativeAppsOnly)
	if err != nil {
		return err
	}
	if err := validateNativePreviewOptions(*nativePreview, *nativePreviewReturn, *nativePreviewRetained, len(trialApps)); err != nil {
		return err
	}
	host, port, err := net.SplitHostPort(*addr)
	if err != nil || net.ParseIP(host) == nil || !net.ParseIP(host).IsLoopback() {
		return fmt.Errorf("control listener must use a numeric loopback address")
	}
	if !validOrigin(*origin) {
		return fmt.Errorf("invalid allowed origin")
	}
	credentials, err := acquireControlCredentials(*keys, *assets, *privateCredentials)
	if err != nil {
		return err
	}
	defer func() { returnErr = errors.Join(returnErr, credentials.Close()) }()
	debug.SetMemoryLimit(32 << 20)
	debug.SetGCPercent(50)
	ctx, cancel := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM, syscall.SIGHUP)
	defer cancel()
	ctx, expiry := context.WithTimeout(ctx, time.Duration(*lease)*time.Second)
	defer expiry()
	var nativeWeb *nativeWebHost
	if webEnabled {
		nativeWeb, err = loadNativeWebHost(*webPack, *webApp, *webSession, expiry)
		if err != nil {
			return err
		}
		if *webCaller {
			nativeWeb.enableRetained()
		}
		if *webControlOnly {
			nativeWeb.controlOnly()
		}
	}
	b := NewBridge(*mqttAddr, 8770, credentials.tls, credentials.root, credentials.path, *config)
	b.credentialStore = credentials.store
	if *homeRecord != "" {
		b.registryPath = *homeRecord
	}
	b.allowRefresh = *refresh
	b.nativePreviewEnabled = *nativePreview
	b.nativePreviewReturnEnabled = *nativePreviewReturn
	b.nativePreviewRetainedEnabled = *nativePreviewRetained
	if err = b.Start(ctx); err != nil {
		return err
	}
	var nativeBackend NativeBackend = BridgeNativeBackend{Bridge: b}
	if len(trialApps) != 0 {
		nativeBackend = restrictNativeApps(nativeBackend, trialApps)
	}
	nativeControl, err := startNativeControl(ctx, nativeBackend, nativeOptions)
	if err != nil {
		expiry()
		<-b.done
		return err
	}
	var nativeDone <-chan struct{}
	if nativeControl != nil {
		nativeDone = nativeControl.done
		defer func() {
			shutdown, stop := context.WithTimeout(context.Background(), 2*time.Second)
			defer stop()
			returnErr = errors.Join(returnErr, nativeControl.closeAndDrain(shutdown))
		}()
	}
	origins := []string{*origin, "http://" + net.JoinHostPort(host, port)}
	h := NewHandler(b, *assets, origins)
	h.nativeWeb = nativeWeb
	srv := &http.Server{Addr: *addr, Handler: h, ReadHeaderTimeout: 5 * time.Second, IdleTimeout: 15 * time.Second, MaxHeaderBytes: 16384}
	if webEnabled {
		srv.ReadTimeout = 3 * time.Second
		srv.WriteTimeout = 3 * time.Second
	}
	ln, err := net.Listen("tcp", *addr)
	if err != nil {
		expiry()
		<-b.done
		return err
	}
	done := make(chan error, 1)
	go func() { done <- srv.Serve(ln) }()
	if webEnabled {
		if *webOpen {
			go func() {
				timer := time.NewTimer(10 * time.Second)
				defer timer.Stop()
				tick := time.NewTicker(100 * time.Millisecond)
				defer tick.Stop()
				for {
					select {
					case <-ctx.Done():
						return
					case <-timer.C:
						log.Printf("native web broker readiness deadline")
						expiry()
						return
					case <-tick.C:
						if b.mc == nil || !b.mc.Connected() {
							continue
						}
						result := b.openRegisteredHome(true)
						if result["ok"] != true {
							log.Printf("native web registered launch unavailable")
							expiry()
						}
						return
					}
				}
			}()
		}
	}
	log.Printf("arcglass-control %s; temporary lease %ds; listener %s", version, *lease, *addr)
	select {
	case <-ctx.Done():
	case <-nativeDone:
		if ctx.Err() == nil {
			err = fmt.Errorf("native endpoint stopped before the control lease ended")
		}
		expiry()
	case err = <-b.credentialFailed:
		expiry()
	case <-b.rejected:
		err = fmt.Errorf("broker rejected session; token refresh disabled for this probe")
		expiry()
	case err = <-done:
		expiry()
	}
	expiry()
	b.hub.Close()
	shutdown, stop := context.WithTimeout(context.Background(), 2*time.Second)
	defer stop()
	srv.Shutdown(shutdown)
	srv.Close()
	<-b.done
	if err != nil && err != http.ErrServerClosed {
		return err
	}
	return nil
}
