package main

// A finite, explicitly enabled browser host for the unchanged C/GLES artifact.
// Assets are sealed and read-only. It adds no native display/plane operation.
import (
	"context"
	"crypto/sha256"
	_ "embed"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net/http"
	"os"
	"path/filepath"
	"regexp"
	"slices"
	"strings"
	"sync"
	"time"
)

//go:embed renderer-sha256.txt
var reviewedRendererHashes string

func reviewedRenderer(digest string) bool {
	return slices.Contains(strings.Fields(reviewedRendererHashes), digest)
}

type nativeWebAsset struct {
	body []byte
	mime string
	gzip bool
}
type nativeWebHost struct {
	assets             map[string]nativeWebAsset
	session, appID     string
	exit               func()
	output             io.Writer
	mu                 sync.Mutex
	reports            int
	launchUsed         bool
	retained           bool
	launchAcknowledged bool
	testExitUsed       bool
	source             *nativeSourceClient
}
type nativeWebManifest struct {
	Token string `json:"token"`
	Phase string `json:"phase"`
	Files []struct {
		Name   string `json:"name"`
		Bytes  int64  `json:"bytes"`
		SHA256 string `json:"sha256"`
	} `json:"files"`
}

func nativeWebOptions(pack, app, session string) error {
	if !regexp.MustCompile("^/var/local/arcglass-local-demo-[a-f0-9]{24}$").MatchString(pack) ||
		!regexp.MustCompile("^[a-f0-9]{24}$").MatchString(session) || app != "3" {
		return errors.New("finite native web trial requires the sealed TV pack, session and YouTube3 restriction")
	}
	return nil
}
func (n *nativeWebHost) controlOnly() {
	n.assets = map[string]nativeWebAsset{"/": {body: []byte("<!doctype html><meta charset=utf-8><title>ArcGlass control probe</title><p>ArcGlass control probe. No graphics context.</p>"), mime: "text/html; charset=utf-8"}}
}
func (n *nativeWebHost) enableRetained() {
	n.retained = true
	n.source = newNativeSourceClient()
	n.assets["/native-control.js"] = nativeWebAsset{body: []byte(nativeWebRetainedController), mime: "application/javascript"}
}

func (n *nativeWebHost) handoffYouTube(ctx context.Context, b *Bridge) error {
	if !n.retained || n.source == nil {
		return errors.New("native caller profile disabled")
	}
	matches := 0
	for _, app := range b.appsList() {
		if fmt.Sprint(app["appId"]) == "3" {
			matches++
			if !strings.EqualFold(fmt.Sprint(app["name"]), "YouTube") {
				return errors.New("installed YouTube identity changed")
			}
		}
	}
	if matches != 1 {
		return errors.New("exact installed YouTube identity unavailable")
	}
	if err := n.source.ownedCallerStack(ctx); err != nil {
		return err
	}
	if err := n.source.command(ctx, nativeSourceYouTube); err != nil {
		return err
	}
	n.mu.Lock()
	defer n.mu.Unlock()
	n.launchAcknowledged = true
	if n.output != nil {
		_ = json.NewEncoder(n.output).Encode(map[string]any{"event": "native-source-command", "operation": "owned-caller-youtube-handoff", "acknowledged": true, "caller": "arcglass-launcher", "target": "3"})
	}
	return nil
}

func (n *nativeWebHost) finishTestYouTube(ctx context.Context) error {
	if !n.retained || n.source == nil {
		return errors.New("native caller profile disabled")
	}
	if err := n.source.controlledYouTubeStack(ctx); err != nil {
		return fmt.Errorf("read foreground before YouTube exit: %w", err)
	}
	if err := n.source.command(ctx, nativeSourceFinishYouTube); err != nil {
		return fmt.Errorf("send YouTube exit request: %w", err)
	}
	n.mu.Lock()
	defer n.mu.Unlock()
	if n.output != nil {
		_ = json.NewEncoder(n.output).Encode(map[string]any{"event": "native-source-command", "operation": "verified-test-youtube-exit", "acknowledged": true, "target": "3", "controlledStackChecked": true})
	}
	return nil
}

func nativeWebCommandContext(r *http.Request) (context.Context, context.CancelFunc) {
	return context.WithTimeout(r.Context(), 2*time.Second)
}
func readNativeWebFile(base, name string, maximum int64) ([]byte, error) {
	p := filepath.Join(base, name)
	resolved, err := filepath.EvalSymlinks(p)
	if err != nil || resolved != p {
		return nil, errors.New("native web asset real path refused")
	}
	f, err := os.Open(p)
	if err != nil {
		return nil, err
	}
	defer f.Close()
	before, err := f.Stat()
	if err != nil {
		return nil, err
	}
	if !before.Mode().IsRegular() || before.Mode().Perm() != 0444 || before.Size() < 1 || before.Size() > maximum {
		return nil, errors.New("native web asset shape refused")
	}
	if err = validateNativeWebIdentity(before); err != nil {
		return nil, err
	}
	raw, err := io.ReadAll(io.LimitReader(f, maximum+1))
	after, e := f.Stat()
	if err != nil || e != nil || int64(len(raw)) != before.Size() || after.Size() != before.Size() || after.ModTime() != before.ModTime() {
		return nil, errors.New("native web asset changed during read")
	}
	return raw, nil
}
func loadNativeWebHost(pack, app, session string, exit func()) (*nativeWebHost, error) {
	if err := nativeWebOptions(pack, app, session); err != nil {
		return nil, err
	}
	raw, err := readNativeWebFile(pack, "assets.json", 16384)
	if err != nil {
		return nil, err
	}
	var manifest nativeWebManifest
	if json.Unmarshal(raw, &manifest) != nil || manifest.Phase != "native" ||
		!regexp.MustCompile("^[a-f0-9]{24}$").MatchString(manifest.Token) || len(manifest.Files) != 7 {
		return nil, errors.New("complete sealed native web pack required")
	}
	allowed := map[string]struct {
		maximum int64
		mime    string
		gzip    bool
	}{
		"page.html":            {32768, "text/html; charset=utf-8", false},
		"arcglass.wasm":        {131072, "application/wasm", false},
		"host.js":              {32768, "application/javascript", false},
		"stream.js":            {16384, "application/javascript", false},
		"trial.js":             {16384, "application/javascript", false},
		"Home/catalog.txt":     {32768, "application/octet-stream", false},
		"Home/textures.bin.gz": {6291456, "application/octet-stream", true},
	}
	host := &nativeWebHost{assets: map[string]nativeWebAsset{}, session: session, appID: app, exit: exit, output: os.Stdout}
	seen := map[string]bool{}
	var total int64
	for _, record := range manifest.Files {
		spec, ok := allowed[record.Name]
		if !ok || seen[record.Name] || record.Bytes < 1 || record.Bytes > spec.maximum {
			return nil, errors.New("native web declaration refused")
		}
		seen[record.Name] = true
		data, e := readNativeWebFile(pack, record.Name, spec.maximum)
		if e != nil {
			return nil, e
		}
		sum := sha256.Sum256(data)
		if int64(len(data)) != record.Bytes || hex.EncodeToString(sum[:]) != record.SHA256 {
			return nil, errors.New("native web asset seal changed")
		}
		if record.Name == "arcglass.wasm" && !reviewedRenderer(record.SHA256) {
			return nil, errors.New("approved C/GLES module required")
		}
		if record.Name == "Home/textures.bin.gz" && record.SHA256 != "764fee3a4ec2e4e5a2e01dc6c3a64806709b5273d4089c280d63014ff4b70a44" {
			return nil, errors.New("approved single-wallpaper pixels required")
		}
		total += int64(len(data))
		if total > 7*1024*1024 {
			return nil, errors.New("native web asset budget")
		}
		if record.Name == "trial.js" {
			continue
		}
		route := "/" + record.Name
		if record.Name == "page.html" {
			page := string(data)
			tag := "data-arcglass-trial=\"" + manifest.Token + "\""
			script := "<script src=\"trial.js\"></script>"
			if strings.Count(page, tag) != 1 || strings.Count(page, script) != 1 {
				return nil, errors.New("native web page template changed")
			}
			page = strings.Replace(page, tag, "data-arcglass-trial=\""+session+"\"", 1)
			data = []byte(strings.Replace(page, script, "<script src=\"native-control.js\"></script>", 1))
			route = "/"
		}
		if spec.gzip {
			route = "/Home/textures.bin"
		}
		host.assets[route] = nativeWebAsset{body: data, mime: spec.mime, gzip: spec.gzip}
	}
	host.assets["/native-control.js"] = nativeWebAsset{body: []byte(nativeWebController), mime: "application/javascript"}
	return host, nil
}
func (n *nativeWebHost) authorized(r *http.Request) bool {
	return r.Method == http.MethodPost && r.Header.Get("Origin") == "http://127.0.0.1:8088" &&
		r.Header.Get("X-ArcGlass-Session") == n.session
}
func (n *nativeWebHost) commandAllowed(r *http.Request) bool {
	if !n.authorized(r) {
		return false
	}
	switch r.URL.Path {
	case "/api/native-test-exit":
		n.mu.Lock()
		defer n.mu.Unlock()
		if !n.retained || !n.launchAcknowledged || n.testExitUsed || r.URL.RawQuery != "" {
			return false
		}
		n.testExitUsed = true
		return true
	case "/api/launch":
		query := r.URL.Query()
		if len(query) != 1 || len(query["appId"]) != 1 || query.Get("appId") != n.appID {
			return false
		}
		n.mu.Lock()
		defer n.mu.Unlock()
		if n.launchUsed {
			return false
		}
		n.launchUsed = true
		return true
	case "/api/native-report", "/api/native-exit":
		return r.URL.RawQuery == ""
	}
	return false
}
func (n *nativeWebHost) report(w http.ResponseWriter, r *http.Request) {
	raw, err := io.ReadAll(io.LimitReader(r.Body, 4097))
	if err != nil || len(raw) < 1 || len(raw) > 4096 || !json.Valid(raw) {
		http.Error(w, "report bound", 400)
		return
	}
	var value map[string]any
	if json.Unmarshal(raw, &value) != nil {
		http.Error(w, "report object required", 400)
		return
	}
	event, _ := value["event"].(string)
	switch event {
	case "loading", "ready", "input", "heartbeat", "launch-requested", "launch-accepted", "retired", "failed", "visibility":
	default:
		http.Error(w, "report event refused", 400)
		return
	}
	n.mu.Lock()
	defer n.mu.Unlock()
	if n.reports >= 256 {
		http.Error(w, "report count", 429)
		return
	}
	n.reports++
	if n.output != nil {
		if err = json.NewEncoder(n.output).Encode(map[string]any{"event": "native-web-report", "value": value}); err != nil {
			http.Error(w, "report unavailable", 503)
			return
		}
	}
	w.WriteHeader(204)
}
func (n *nativeWebHost) serveAsset(w http.ResponseWriter, r *http.Request) bool {
	if r.Method != http.MethodGet {
		return false
	}
	asset, ok := n.assets[r.URL.Path]
	if !ok {
		return false
	}
	w.Header().Set("Content-Type", asset.mime)
	w.Header().Set("Content-Length", fmt.Sprint(len(asset.body)))
	if asset.gzip {
		w.Header().Set("Content-Encoding", "gzip")
	}
	_, _ = w.Write(asset.body)
	return true
}

const nativeWebController = `(function(){'use strict';
const session=document.body.getAttribute('data-arcglass-trial'),demo=window.ArcGlassDemo;
if(!/^[a-f0-9]{24}$/.test(session)||!demo)throw Error('Owned native control session required');
let ending=false,ready=false,launching=false,lastLaunchKey=-1,heartbeat;
let visibilityEpoch=0;
function ownsInput(){return !document.hidden&&(!demo.ownsInput||demo.ownsInput());}
const headers={'Content-Type':'application/json','X-ArcGlass-Session':session};
function report(event,extra={},snapshot=demo.snapshot()){return fetch('/api/native-report',{method:'POST',headers,keepalive:true,
body:JSON.stringify({event,...extra,control:{appLaunchingEnabled:true,targetAppId:'3',launching},snapshot})}).catch(()=>{});}
async function retire(reason,exit){if(ending)return;ending=true;clearInterval(heartbeat);clearTimeout(lease);
try{await demo.stop(reason);await report('retired',{reason});if(exit)await fetch('/api/native-exit',{method:'POST',headers,body:'{}',keepalive:true});}
catch(error){report('failed',{error:String(error)});}
finally{if(exit)window.close();}}
const lease=setTimeout(()=>retire('immutable-30-second-lease',true),30000);
document.addEventListener('visibilitychange',()=>{visibilityEpoch++;report('visibility',{visibility:document.visibilityState});if(document.hidden)retire('hidden',false);});
document.addEventListener('keydown',event=>{
if(!event.isTrusted||!ownsInput())return;
if(ending){event.stopImmediatePropagation();return;}
if(event.key!=='Backspace'&&event.key!=='Escape')return;
const state=demo.snapshot();
if(state.ready&&state.area===1&&!state.editing){
event.preventDefault();event.stopImmediatePropagation();retire('dock-back',true);}
},true);
document.addEventListener('keydown',async event=>{
if(ending||!ownsInput()||!event.isTrusted)return;
const state=demo.snapshot();report('input',{key:event.key,trusted:event.isTrusted,repeat:event.repeat},state);
if(event.key!=='Enter'||event.repeat||launching||state.keys===lastLaunchKey||state.intentKind!==1||state.intentIndex!==2)return;
launching=true;lastLaunchKey=state.keys;const launchVisibility=visibilityEpoch,launchPresentation=demo.presentationEpoch;await report('launch-requested',{appId:'3'},state);
// Diagnostic delivery may resume after BACK, expiry or a visibility excursion.
// Never dispatch an action belonging to the page's earlier foreground lifetime.
if(ending||!ownsInput()||visibilityEpoch!==launchVisibility||demo.presentationEpoch!==launchPresentation)return;
// Finish and report finite-trial GPU retirement while this page can still run.
// The TV may suspend its document immediately after the native handoff.
await retire('app-handoff',false);
try{const retired=demo.snapshot();
if(!retired.stopped||retired.rendererAlive!==false||!retired.ownGpuResourcesReleased||!retired.ownContextLost||!retired.nativeMemoryReferenceReleased)
throw Error('Owned renderer retirement incomplete; app launch refused');
if(!ownsInput()||visibilityEpoch!==launchVisibility||demo.presentationEpoch!==launchPresentation)throw Error('Owned page visibility changed before app handoff');
const response=await fetch('/api/launch?appId=3',{method:'POST',headers,body:'{}'});const value=await response.json();
if(!response.ok||value.ok!==true)throw Error(value.error||'Application launch unavailable');
report('launch-accepted',{appId:'3',status:value.status});}
catch(error){launching=false;await report('failed',{error:String(error)});
try{await fetch('/api/native-exit',{method:'POST',headers,body:'{}',keepalive:true});}finally{window.close();}}
});
heartbeat=setInterval(()=>{const state=demo.snapshot();if(state.failed){report('failed');retire('failure',true);}
else if(state.ready&&!ready){ready=true;report('ready');}else report('heartbeat');},500);
report('loading');
})();`

// Separate opt-in controller: the base C/GLES host pauses drawing while hidden.
// Its immutable30s frontend lease and independent60s TV restorer stay in force.
const nativeWebRetainedController = `(function(){'use strict';
const session=document.body.getAttribute('data-arcglass-trial'),demo=window.ArcGlassDemo;
if(!/^[a-f0-9]{24}$/.test(session)||!demo)throw Error('Owned native control session required');
const instance='i'+Date.now().toString(36)+'-'+Math.random().toString(36).slice(2);
let ending=false,ready=false,launching=false,heartbeat,lastLaunchKey=-1;
let visibilityEpoch=0;
function ownsInput(){return !document.hidden&&(!demo.ownsInput||demo.ownsInput());}
const headers={'Content-Type':'application/json','X-ArcGlass-Session':session};
function report(event,extra={},snapshot=demo.snapshot()){return fetch('/api/native-report',{method:'POST',headers,keepalive:true,
body:JSON.stringify({event,instance,...extra,control:{nativeCallerEnabled:true,targetAppId:'3',launching},snapshot})}).catch(()=>{});}
async function retire(reason,exit){if(ending)return;ending=true;clearInterval(heartbeat);clearTimeout(lease);
try{await demo.stop(reason);await report('retired',{reason});if(exit)await fetch('/api/native-exit',{method:'POST',headers,body:'{}',keepalive:true});}
catch(error){report('failed',{error:String(error)});}finally{if(exit)window.close();}}
const lease=setTimeout(()=>retire('immutable-30-second-lease',true),30000);
document.addEventListener('visibilitychange',()=>{visibilityEpoch++;report('visibility',{visibility:document.visibilityState});});
document.addEventListener('keydown',event=>{
if(!event.isTrusted||!ownsInput())return;
if(ending){event.stopImmediatePropagation();return;}
if(event.key!=='Backspace'&&event.key!=='Escape')return;
const state=demo.snapshot();
if(state.ready&&state.area===1&&!state.editing){
event.preventDefault();event.stopImmediatePropagation();retire('dock-back',true);}
},true);
document.addEventListener('keydown',async event=>{
if(ending||!ownsInput()||!event.isTrusted)return;
const state=demo.snapshot();report('input',{key:event.key,trusted:event.isTrusted,repeat:event.repeat},state);
if(event.key!=='Enter'||event.repeat||launching||state.keys===lastLaunchKey||state.intentKind!==1||state.intentIndex!==2)return;
launching=true;lastLaunchKey=state.keys;const launchVisibility=visibilityEpoch,launchPresentation=demo.presentationEpoch;await report('launch-requested',{appId:'3'},state);
// Diagnostic delivery may resume after BACK, expiry or a visibility excursion.
// Never dispatch an action belonging to the page's earlier foreground lifetime.
if(ending||!ownsInput()||visibilityEpoch!==launchVisibility||demo.presentationEpoch!==launchPresentation)return;
try{const response=await fetch('/api/launch?appId=3',{method:'POST',headers,body:'{}'});const value=await response.json();
if(!response.ok||value.ok!==true)throw Error(value.error||'Native application handoff unavailable');
report('launch-accepted',{appId:'3',status:value.status});}
catch(error){await report('failed',{error:String(error)});retire('launch-failed',true);}
});
heartbeat=setInterval(()=>{const state=demo.snapshot();if(state.failed){report('failed');retire('failure',true);}
else if(state.ready&&!ready){ready=true;report('ready');}else report('heartbeat');},500);
report('loading');
})();`
