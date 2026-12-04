package main

// Actual C scene/action coordinator -> private test Unix socket -> Go control
// backend -> mock MQTT pipe. No TV, paired identity or vendor service is used.
import (
	"bytes"
	"context"
	"encoding/json"
	"net"
	"os"
	"os/exec"
	"path/filepath"
	"testing"
	"time"
)

func buildNativeCClient(t *testing.T) string {
	t.Helper()
	compiler, err := exec.LookPath("cc")
	if err != nil {
		t.Skip("host C compiler required for cross-language proof")
	}
	working, err := os.Getwd()
	if err != nil {
		t.Fatal(err)
	}
	root := filepath.Dir(working)
	build := t.TempDir()
	source, binary := filepath.Join(build, "client.c"), filepath.Join(build, "client")
	if err = os.WriteFile(source, []byte(nativeCClientFixture), 0600); err != nil {
		t.Fatal(err)
	}
	command := exec.Command(compiler, "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
		"-I"+filepath.Join(root, "native/platform"), "-I"+filepath.Join(root, "native/home"), source,
		filepath.Join(root, "native/platform/control-message.c"), filepath.Join(root, "native/home/actions.c"),
		filepath.Join(root, "native/home/scene.c"), filepath.Join(root, "native/home/preferences.c"), "-lm", "-o", binary)
	if output, err := command.CombinedOutput(); err != nil {
		t.Fatalf("C client: %v\n%s", err, output)
	}
	return binary
}

func TestNativeCSceneThroughGoControlAndMockMQTT(t *testing.T) {
	client := buildNativeCClient(t)
	for _, kind := range []string{"app", "source", "settings", "home"} {
		t.Run(kind, func(t *testing.T) {
			// Keep the Unix pathname below the platform sockaddr bound.
			directory, err := os.MkdirTemp("/tmp", "agc-")
			if err != nil {
				t.Fatal(err)
			}
			t.Cleanup(func() { os.RemoveAll(directory) })
			path := filepath.Join(directory, "control.sock")
			listener, err := net.Listen("unix", path)
			if err != nil {
				t.Fatal(err)
			}
			if err = os.Chmod(path, 0600); err != nil {
				listener.Close()
				t.Fatal(err)
			}
			b, _, reader := transportBridge(t)
			primeApps(b)
			payload := make(chan map[string]any, 1)
			if kind == "app" || kind == "source" {
				go func() {
					if kind == "source" {
						_, _, err := readPacket(reader)
						if err != nil {
							payload <- nil
							return
						}
						b.onMessage("/x/sourcelist", []byte(`[{"sourceid":"HDMI3","sourcename":"HDMI 3","displayname":"Xbox","has_signal":"1","is_signal":"0","deviceMetadata":"retained"}]`))
					}
					h, p, err := readPacket(reader)
					if err != nil {
						payload <- nil
						return
					}
					_, raw, err := parsePublish(h, p)
					var got map[string]any
					if err != nil || json.Unmarshal(raw, &got) != nil {
						payload <- nil
						return
					}
					payload <- got
				}()
			}
			server, err := NewNativeServer(BridgeNativeBackend{Bridge: b}, time.Second, 2*time.Second, time.Second)
			if err != nil {
				listener.Close()
				t.Fatal(err)
			}
			ctx, cancel := context.WithCancel(context.Background())
			done := make(chan error, 1)
			go func() { done <- server.Serve(ctx, listener) }()
			t.Cleanup(func() {
				cancel()
				select {
				case err := <-done:
					if err != nil {
						t.Errorf("serve: %v", err)
					}
				case <-time.After(3 * time.Second):
					t.Error("serve did not stop")
				}
				drain, stop := context.WithTimeout(context.Background(), 3*time.Second)
				defer stop()
				if err := server.Drain(drain); err != nil {
					t.Errorf("drain: %v", err)
				}
			})
			commandCtx, stop := context.WithTimeout(context.Background(), 5*time.Second)
			defer stop()
			command := exec.CommandContext(commandCtx, client, path, kind)
			var stderrBuffer bytes.Buffer
			command.Stderr = &stderrBuffer
			raw, err := command.Output()
			if err != nil {
				t.Fatalf("C client %s: %v %s", kind, err, stderrBuffer.String())
			}
			reply, err := decodeNativeReply(raw)
			if err != nil {
				t.Fatal(err)
			}
			if reply.Command.Token != ^uint64(0) || reply.Command.Epoch != uint64(0x8000000000000001) ||
				reply.Command.Revision != uint64(0x0102030405060708) {
				t.Fatal("uint64 identity lost", reply)
			}
			if kind == "app" || kind == "source" {
				if reply.Status != nativeRequested || reply.Reason != nativeReasonNone {
					t.Fatal(reply)
				}
				select {
				case got := <-payload:
					if kind == "app" {
						if got["appId"] != "yt" {
							t.Fatal(got)
						}
					} else {
						if got["sourceid"] != "HDMI3" || got["displayname"] != "Xbox" || got["deviceMetadata"] != "retained" {
							t.Fatal(got)
						}
					}
				case <-time.After(time.Second):
					t.Fatal("no mock MQTT command")
				}
			} else if reply.Status != nativeUnavailable || reply.Reason != nativeReasonUnsupported {
				t.Fatal(reply)
			}
		})
	}
}

const nativeCClientFixture = `
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE
#include "actions.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

static void write_all(int fd,const unsigned char *data,size_t count) {
    while(count) {
        size_t chunk=count>7?7:count;
        ssize_t n=write(fd,data,chunk);
        if(n<0&&errno==EINTR)continue;
        assert(n>0);data+=(size_t)n;count-=(size_t)n;
    }
}
int main(int argc,char **argv) {
    assert(argc==3);
    ag_home_action_catalog catalog={.revision=UINT64_C(0x0102030405060708)};
    catalog.favorites[0].kind=AG_CONTROL_APP;strcpy(catalog.favorites[0].target,"yt");
    catalog.source_count=1;catalog.sources[0].kind=AG_CONTROL_SOURCE;strcpy(catalog.sources[0].target,"HDMI3");
    ag_home_actions actions;uint64_t epoch=UINT64_C(0x8000000000000001);
    assert(ag_home_actions_init(&actions,&catalog,0)&&ag_home_actions_scope(&actions,epoch,true,1));
    actions.last_token=UINT64_MAX-1; /* Boundary fixture, never production mutation. */
    ag_home_action_effect effect;ag_home_action_status queued;
    if(!strcmp(argv[2],"app")) {
        ag_home_scene scene;ag_home_scene_intent intent;
        assert(ag_home_scene_init(&scene,1,0)&&ag_home_scene_input(&scene,AG_HOME_KEY_OK,1,&intent));
        assert(intent.kind==AG_HOME_INTENT_FAVORITE&&intent.index==0);
        queued=ag_home_actions_submit(&actions,epoch,intent,2,&effect);
    } else if(!strcmp(argv[2],"source"))queued=ag_home_actions_source(&actions,epoch,0,2,&effect);
    else if(!strcmp(argv[2],"settings"))queued=ag_home_actions_submit(&actions,epoch,
        (ag_home_scene_intent){.kind=AG_HOME_INTENT_SETTINGS},2,&effect);
    else {assert(!strcmp(argv[2],"home"));queued=ag_home_actions_stock_home(&actions,epoch,true,2,&effect);}
    assert(queued==AG_HOME_ACTION_QUEUED);
    ag_control_request request;unsigned char frame[128];
    assert(ag_home_actions_take(&actions,3,&request)&&ag_control_request_encode(&request,frame,sizeof(frame)));
    int fd=socket(AF_UNIX,SOCK_STREAM,0);assert(fd>=0);
    struct timeval timeout={.tv_sec=3};
    assert(!setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout)));
    assert(!setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof(timeout)));
    struct sockaddr_un address={.sun_family=AF_UNIX};
    assert(strlen(argv[1])<sizeof(address.sun_path));strcpy(address.sun_path,argv[1]);
    assert(!connect(fd,(struct sockaddr *)&address,sizeof(address)));
    write_all(fd,frame,sizeof(frame));assert(!shutdown(fd,SHUT_WR));
    size_t count=0;
    while(count<sizeof(frame)) {
        ssize_t n=read(fd,frame+count,sizeof(frame)-count);
        if(n<0&&errno==EINTR)continue;
        assert(n>0);count+=(size_t)n;
    }
    unsigned char extra;assert(read(fd,&extra,1)==0);close(fd);
    ag_control_response response;assert(ag_control_response_decode(frame,sizeof(frame),&response));
    assert(ag_control_response_matches(&response,&request));
    assert(ag_home_actions_complete(&actions,&response,4,&effect)==AG_HOME_ACTION_COMPLETION_ACCEPTED);
    assert(effect.has_result&&actions.active&&actions.epoch==epoch&&!actions.in_flight&&!actions.has_queued);
    assert(fwrite(frame,1,sizeof(frame),stdout)==sizeof(frame));return 0;
}
`
