package main

// Real C control worker and Home owner, authenticated in both directions by
// kernel UID/PID, against an ArcGlass private listener and mock MQTT transport.
import (
	"bufio"
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"net"
	"os"
	"os/exec"
	"path/filepath"
	"strconv"
	"strings"
	"sync/atomic"
	"testing"
	"time"
)

func buildNativeWorkerClient(t *testing.T) string {
	t.Helper()
	compiler, err := exec.LookPath("cc")
	if err != nil {
		t.Skip("host C compiler required")
	}
	working, err := os.Getwd()
	if err != nil {
		t.Fatal(err)
	}
	root, build := filepath.Dir(working), t.TempDir()
	source, binary := filepath.Join(build, "worker.c"), filepath.Join(build, "worker")
	if err = os.WriteFile(source, []byte(nativeWorkerFixture), 0600); err != nil {
		t.Fatal(err)
	}
	args := []string{"-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-pthread",
		"-I" + filepath.Join(root, "native/platform"), "-I" + filepath.Join(root, "native/home"), source}
	for _, name := range []string{"control-worker", "control-client", "control-message", "native-key-symbols"} {
		args = append(args, filepath.Join(root, "native/platform", name+".c"))
	}
	for _, name := range []string{"actions", "runtime", "scene", "input", "preferences", "preference-jobs", "wallpaper-picker"} {
		args = append(args, filepath.Join(root, "native/home", name+".c"))
	}
	args = append(args, "-lm", "-o", binary)
	if output, err := exec.Command(compiler, args...).CombinedOutput(); err != nil {
		t.Fatalf("C worker: %v\n%s", err, output)
	}
	return binary
}

func TestNativeWorkerPrivateEndpointKeepsHomeResponsive(t *testing.T) {
	client := buildNativeWorkerClient(t)
	for _, mode := range []string{"requested", "cancel", "stop"} {
		t.Run(mode, func(t *testing.T) {
			directory, err := os.MkdirTemp("/tmp", "agw-")
			if err != nil {
				t.Fatal(err)
			}
			t.Cleanup(func() { os.RemoveAll(directory) })
			directory, err = filepath.EvalSymlinks(directory)
			if err != nil {
				t.Fatal(err)
			}
			ctx, cancel := context.WithTimeout(context.Background(), 15*time.Second)
			defer cancel()
			command := exec.CommandContext(ctx, client, directory, strconv.Itoa(os.Getpid()), mode)
			var stderr bytes.Buffer
			command.Stderr = &stderr
			stdin, err := command.StdinPipe()
			if err != nil {
				t.Fatal(err)
			}
			stdout, err := command.StdoutPipe()
			if err != nil {
				t.Fatal(err)
			}
			if err = command.Start(); err != nil {
				t.Fatal(err)
			}
			waited := false
			t.Cleanup(func() {
				stdin.Close()
				if !waited {
					command.Process.Kill()
					command.Wait()
				}
			})
			fail := func(message string) {
				command.Process.Kill()
				if !waited {
					command.Wait()
					waited = true
				}
				t.Fatalf("%s; C stderr: %s", message, stderr.String())
			}
			reader := bufio.NewReader(stdout)
			line := func(want string) {
				got, e := reader.ReadString('\n')
				if e != nil || strings.TrimSpace(got) != want {
					fail(fmt.Sprintf("wanted %q got %q (%v)", want, got, e))
				}
			}
			line("ready")
			endpoint, err := NewNativePrivateEndpoint(directory, NativePeerPolicy{UID: uint32(os.Geteuid()), PID: command.Process.Pid})
			if err != nil {
				fail(err.Error())
			}
			b, _, brokerReader := transportBridge(t)
			primeApps(b)
			entered, release := make(chan struct{}), make(chan struct{})
			var calls atomic.Int32
			backend := NativeBackendFunc(func(operation context.Context, request NativeCommand) NativeReply {
				calls.Add(1)
				close(entered)
				select {
				case <-release:
					return (BridgeNativeBackend{Bridge: b}).ExecuteNative(operation, request)
				case <-operation.Done():
					return NativeReply{Command: request, Status: nativeUncertain, Reason: nativeReasonDeadline}
				}
			})
			server, err := NewNativeServer(backend, time.Second, 10*time.Second, time.Second)
			if err != nil {
				endpoint.Close()
				fail(err.Error())
			}
			serverCtx, stop := context.WithCancel(ctx)
			done := make(chan error, 1)
			go func() { done <- server.Serve(serverCtx, endpoint) }()
			t.Cleanup(func() {
				stop()
				select {
				case err := <-done:
					if err != nil {
						t.Errorf("serve: %v", err)
					}
				case <-time.After(3 * time.Second):
					t.Error("serve did not stop")
				}
				drain, end := context.WithTimeout(context.Background(), 3*time.Second)
				defer end()
				if err := server.Drain(drain); err != nil {
					t.Errorf("drain: %v", err)
				}
			})
			payload := make(chan map[string]any, 1)
			go func() {
				h, p, e := readPacket(brokerReader)
				if e != nil {
					payload <- nil
					return
				}
				_, raw, e := parsePublish(h, p)
				var got map[string]any
				if e != nil || json.Unmarshal(raw, &got) != nil {
					payload <- nil
					return
				}
				payload <- got
			}()
			if _, err = stdin.Write([]byte{'s'}); err != nil {
				fail(err.Error())
			}
			line("submitted")
			select {
			case <-entered:
			case <-ctx.Done():
				fail("backend not entered")
			}
			if _, err = stdin.Write([]byte{'g'}); err != nil {
				fail(err.Error())
			}
			line("frames 500")
			if calls.Load() != 1 {
				fail("unexpected backend count")
			}
			if mode == "requested" {
				close(release)
				line("result requested")
			} else {
				line("result uncertain")
				// Client completion is NOT backend drain: it is still held here.
				select {
				case <-payload:
					fail("backend published before release")
				default:
				}
				close(release)
			}
			if err = command.Wait(); err != nil {
				waited = true
				fail(err.Error())
			}
			waited = true
			select {
			case got := <-payload:
				if got["appId"] != "yt" {
					t.Fatal(got)
				}
			case <-ctx.Done():
				t.Fatal("mock publish missing")
			}
			if calls.Load() != 1 {
				t.Fatal("request was repeated")
			}
		})
	}
}

// Keep compile-time dependence on the listener contract explicit.
var _ net.Listener = (*NativePrivateEndpoint)(nil)

func TestNativeServerReportsPrivateEndpointCleanupFailure(t *testing.T) {
	directory, err := os.MkdirTemp("/tmp", "agw-close-")
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { os.RemoveAll(directory) })
	directory, err = filepath.EvalSymlinks(directory)
	if err != nil {
		t.Fatal(err)
	}
	endpoint, err := NewNativePrivateEndpoint(directory, ownNativePeer())
	if err != nil {
		t.Fatal(err)
	}
	ctx, cancel := context.WithCancel(context.Background())
	server, err := NewNativeServer(NativeBackendFunc(func(context.Context, NativeCommand) NativeReply {
		t.Error("cleanup test must not execute a command")
		return NativeReply{}
	}), time.Second, time.Second, time.Second)
	if err != nil {
		endpoint.Close()
		t.Fatal(err)
	}
	// The endpoint owns the former socket identity, not this replacement file.
	if err = os.Remove(endpoint.Path()); err != nil {
		endpoint.Close()
		t.Fatal(err)
	}
	if err = os.WriteFile(endpoint.Path(), []byte("preserve replacement"), 0600); err != nil {
		endpoint.Close()
		t.Fatal(err)
	}
	cancel()
	if err = server.Serve(ctx, endpoint); err == nil {
		t.Fatal("cleanup failure was hidden")
	}
	drain, stop := context.WithTimeout(context.Background(), time.Second)
	defer stop()
	if err = server.Drain(drain); err != nil {
		t.Fatal(err)
	}
	data, err := os.ReadFile(endpoint.Path())
	if err != nil || string(data) != "preserve replacement" {
		t.Fatal("replacement changed", string(data), err)
	}
}

func TestNativeCleanupKeepsErrorsJoinedWithAlreadyClosed(t *testing.T) {
	cleanup := errors.New("replacement must be preserved")
	if err := nativeCleanupError(fmt.Errorf("close: %w", net.ErrClosed)); err != nil {
		t.Fatal(err)
	}
	for _, err := range []error{errors.Join(net.ErrClosed, cleanup), fmt.Errorf("close: %w", errors.Join(net.ErrClosed, cleanup))} {
		if filtered := nativeCleanupError(err); filtered == nil || !errors.Is(filtered, cleanup) {
			t.Fatal("real cleanup error hidden", filtered)
		}
	}
}

const nativeWorkerFixture = `
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE
#include "control-worker.h"
#include "actions.h"
#include "runtime.h"
#include <assert.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static uint64_t clock_ms(void) {
    struct timespec t;assert(!clock_gettime(CLOCK_MONOTONIC,&t));
    return (uint64_t)t.tv_sec*1000+(uint64_t)t.tv_nsec/1000000;
}
static ag_home_scene_assets assets(void) {
    ag_home_scene_assets a={.revision=1,.texture_count=13};
    ag_home_sprite s={.texture_index=3,.uv={0,0,1,1}};
    a.wallpaper=a.deck_blur=a.grid_frost=a.grid_deck_blur=a.glass_tint=a.shelf_shadow=
        a.focus_shadow=a.topbar=a.top_focus=a.title=s;
    a.wallpaper.texture_index=0;a.deck_blur.texture_index=1;
    a.grid_frost.texture_index=a.grid_deck_blur.texture_index=2;
    for(unsigned i=0;i<6;i++)a.favorites[i]=s;
    for(unsigned i=0;i<11;i++)a.apps[i]=s;
    for(unsigned i=0;i<11;i++)a.glyphs[i]=(ag_home_glyph){.sprite=s,.width=20,.height=40,.advance=i==10?8:18};
    return a;
}
static void gate(char expected) {char byte;assert(read(STDIN_FILENO,&byte,1)==1&&byte==expected);}
int main(int argc,char **argv) {
    assert(argc==4);
    ag_control_client_config config={.peer_uid=(uint32_t)geteuid(),.peer_pid=(uint32_t)strtoul(argv[2],NULL,10),.timeout_ms=5000};
    assert(strlen(argv[1])<sizeof(config.directory));strcpy(config.directory,argv[1]);
    ag_control_worker *worker=ag_control_worker_create(&config);assert(worker);
    ag_home_preferences p;assert(ag_home_preferences_defaults(&p));
    ag_home_wallpaper_catalog choices={.count=1,.page_count=1};strcpy(choices.pages[0],"page.rgb");
    strcpy(choices.items[0].id,p.wallpaper_id);strcpy(choices.items[0].bundle,"wall-cappadocia");
    ag_home_scene_assets a=assets();ag_home_runtime r;uint64_t now=0;
    assert(ag_home_runtime_init(&r,&a,&choices,0,&p,now)&&ag_home_runtime_scope(&r,1,true,++now));
    ag_home_action_catalog catalog={.revision=1};catalog.favorites[0].kind=AG_CONTROL_APP;
    strcpy(catalog.favorites[0].target,"yt");ag_home_actions actions;
    assert(ag_home_actions_init(&actions,&catalog,now)&&ag_home_actions_scope(&actions,1,true,++now));
    puts("ready");fflush(stdout);gate('s');
    ag_home_runtime_effect effect;
    assert(ag_home_runtime_native(&r,1,0xf00b,1,0,++now,&effect)==AG_HOME_INPUT_UPDATED);
    assert(ag_home_runtime_native(&r,1,0xf00b,2,0,++now,&effect)==AG_HOME_INPUT_UPDATED);
    assert(effect.action.kind==AG_HOME_INTENT_FAVORITE);
    ag_home_action_effect action;
    assert(ag_home_actions_submit(&actions,1,effect.action,++now,&action)==AG_HOME_ACTION_QUEUED);
    ag_control_request request;assert(ag_home_actions_take(&actions,++now,&request));
    uint64_t deadline=clock_ms()+5000;
    while(!ag_control_worker_submit(worker,&request)){assert(clock_ms()<deadline);sched_yield();}
    puts("submitted");fflush(stdout);gate('g');
    for(unsigned i=0;i<500;i++) {
        assert(ag_home_runtime_native(&r,1,i%2?0xf000:0xf001,1,0,++now,&effect)>=AG_HOME_INPUT_IGNORED);
        assert(effect.action.kind==AG_HOME_INTENT_NONE);
        ag_home_quad q[64];size_t count=0;bool waiting=false;
        assert(ag_home_runtime_build(&r,12,34,++now,q,64,&count,&waiting)&&count&&!waiting);
        ag_control_client_result pending;assert(!ag_control_worker_take_result(worker,&pending));
        ag_control_request duplicate=request;duplicate.token++;
        assert(!ag_control_worker_submit(worker,&duplicate));
    }
    puts("frames 500");fflush(stdout);
    if(!strcmp(argv[3],"cancel")) {
        deadline=clock_ms()+5000;
        while(!ag_control_worker_cancel(worker,request.token)){assert(clock_ms()<deadline);sched_yield();}
    } else if(!strcmp(argv[3],"stop"))assert(ag_control_worker_request_stop(worker));
    else assert(!strcmp(argv[3],"requested"));
    ag_control_client_result result;deadline=clock_ms()+5000;
    while(!ag_control_worker_take_result(worker,&result)){assert(clock_ms()<deadline);sched_yield();}
    assert(result.request_fully_sent);
    bool expected=!strcmp(argv[3],"requested");
    if(expected)assert(result.outcome==AG_CONTROL_CLIENT_REPLIED&&result.response.status==AG_CONTROL_REQUESTED);
    else assert(result.outcome==AG_CONTROL_CLIENT_CANCELLED&&result.response.status==AG_CONTROL_UNCERTAIN);
    assert(ag_home_actions_complete(&actions,&result.response,++now,&action)==AG_HOME_ACTION_COMPLETION_ACCEPTED);
    assert(action.has_result&&actions.active&&r.input.active&&r.input.epoch==1);
    assert(ag_control_worker_request_stop(worker)&&ag_control_worker_destroy(worker));
    puts(expected?"result requested":"result uncertain");fflush(stdout);return 0;
}
`
