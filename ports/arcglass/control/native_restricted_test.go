package main

import (
	"context"
	"testing"
)

func TestRestrictedNativeTrialExecutesOnlyExactApp(t *testing.T) {
	calls := 0
	backend := restrictNativeApp(NativeBackendFunc(func(_ context.Context, c NativeCommand) NativeReply {
		calls++
		return NativeReply{Command: c, Status: nativeRequested}
	}), "fixture.youtube")
	for _, c := range []NativeCommand{{Opcode: nativeSwitchSource, Target: "TV"}, {Opcode: nativeLaunchApp, Target: "other"}, {Opcode: nativeStockHome}, {Opcode: nativeStockSettings}} {
		c.Token = 1
		c.Epoch = 1
		c.Revision = 1
		r := backend.ExecuteNative(context.Background(), c)
		if r.Status != nativeUnavailable || r.Reason != nativeReasonUnsupported || calls != 0 {
			t.Fatal(r, calls)
		}
	}
	c := NativeCommand{Opcode: nativeLaunchApp, Target: "fixture.youtube", Token: 1, Epoch: 1, Revision: 1}
	r := backend.ExecuteNative(context.Background(), c)
	if r.Status != nativeRequested || calls != 1 {
		t.Fatal(r, calls)
	}
}

func TestNativeTrialAppPolicyRequiresExactBoundedDistinctIDs(t *testing.T) {
	for _, v := range [][3]string{{"", "a", ""}, {"x", "a", "b"}, {"x", "", "a,"}, {"x", "", "a,a"}, {"x", "", "a,b,c,d,e,f,g"}, {"x", "", "a, b"}, {"x", "", "a,http://example"}} {
		if _, err := nativeTrialApps(v[0], v[1], v[2]); err == nil {
			t.Fatal("unsafe policy accepted", v)
		}
	}
	for _, v := range [][3]string{{"", "", ""}, {"x", "3", ""}, {"x", "", "2568,sidee_nuvio_linux,3,351,1,2256"}} {
		if _, err := nativeTrialApps(v[0], v[1], v[2]); err != nil {
			t.Fatal(v, err)
		}
	}
}

func TestNativeTrialAppSetCannotAuthorizeOtherCommandsOrBeMutated(t *testing.T) {
	ids := []string{"2568", "sidee_nuvio_linux", "3", "351", "1", "2256"}
	calls := 0
	backend := restrictNativeApps(NativeBackendFunc(func(_ context.Context, c NativeCommand) NativeReply {
		calls++
		return NativeReply{Command: c, Status: nativeRequested}
	}), ids)
	ids[0] = "unreviewed"
	for _, id := range []string{"2568", "sidee_nuvio_linux", "3", "351", "1", "2256"} {
		c := NativeCommand{Opcode: nativeLaunchApp, Target: id, Token: 1, Epoch: 1, Revision: 1}
		if backend.ExecuteNative(context.Background(), c).Status != nativeRequested {
			t.Fatal(id)
		}
	}
	for _, c := range []NativeCommand{{Opcode: nativeLaunchApp, Target: "unreviewed"}, {Opcode: nativeLaunchApp, Target: "arcglass-launcher"}, {Opcode: nativeSwitchSource, Target: "3"}, {Opcode: nativeStockSettings}, {Opcode: nativeStockHome}} {
		if r := backend.ExecuteNative(context.Background(), c); r.Status != nativeUnavailable || r.Reason != nativeReasonUnsupported {
			t.Fatal(r)
		}
	}
	if calls != 6 {
		t.Fatal(calls)
	}
}
