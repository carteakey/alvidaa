package main

import (
	"testing"
	"time"
)

func TestStandbyReturnRequiresBothPowerEventsAndStableStock(t *testing.T) {
	now := time.Unix(100, 0)
	for _, sequence := range [][]string{
		{"remote_launcher"}, {"fake_sleep_1", "remote_launcher"},
		{"fake_sleep_0", "remote_launcher"}, {"fake_sleep_0", "app", "fake_sleep_1", "remote_launcher"},
	} {
		var wake standbyReturn
		for i, state := range sequence {
			if wake.observe(state, uint64(i+1), now) {
				t.Fatalf("incomplete power cycle allowed a return: %v", sequence)
			}
		}
	}
	var wake standbyReturn
	wake.observe("fake_sleep_0", 1, now)
	wake.observe("remote_launcher", 2, now)
	wake.observe("fake_sleep_1", 3, now.Add(time.Hour))
	if !wake.observe("remote_launcher", 4, now.Add(time.Hour)) || wake.observe("remote_launcher", 4, now.Add(time.Hour)) {
		t.Fatal("expected exactly one pending stock visit")
	}
	if wake.takeStock(2, "stock", now.Add(time.Hour)) || !wake.takeStock(4, "stock", now.Add(time.Hour+standbyStockSettle)) || wake.takeStock(4, "stock", now.Add(time.Hour+time.Second)) {
		t.Fatal("return must consume the live visit once")
	}
	if wake.observe("remote_launcher", 8, now.Add(time.Hour+time.Second)) {
		t.Fatal("ordinary HOME must still reach VIDAA")
	}
}

func TestStandbyReturnLeavesAppsInputsSettingsAndLateHomeAlone(t *testing.T) {
	now := time.Unix(100, 0)
	for _, intervening := range []string{"app", "sourceswitch", "remote_setting", "livetv", "cast", "unrecognized"} {
		var w standbyReturn
		w.observe("fake_sleep_0", 1, now)
		w.observe("fake_sleep_1", 1, now)
		w.observe("remote_launcher", 2, now)
		w.observe(intervening, 3, now)
		if w.takeStock(2, "stock", now) || w.observe("remote_launcher", 4, now) {
			t.Errorf("stock redirected after %s", intervening)
		}
	}
	var w standbyReturn
	w.observe("fake_sleep_0", 1, now)
	w.observe("fake_sleep_1", 2, now)
	if w.observe("remote_launcher", 3, now.Add(standbyWakeWindow+time.Second)) {
		t.Fatal("late ordinary HOME retained a wake")
	}
	w.observe("fake_sleep_0", 4, now)
	w.observe("fake_sleep_1", 5, now)
	w.observe("remote_launcher", 6, now)
	if w.takeStock(6, "stock", now.Add(standbyWakeWindow+time.Second)) {
		t.Fatal("a delayed callback consumed an expired wake")
	}
}

func TestStandbyDuplicateNotificationOrSecondSleepInvalidatesOldTimer(t *testing.T) {
	now := time.Unix(100, 0)
	var w standbyReturn
	w.observe("fake_sleep_0", 1, now)
	w.observe("fake_sleep_1", 2, now)
	w.observe("remote_launcher", 3, now)
	w.observe("fake_sleep_1", 4, now.Add(time.Millisecond))
	if w.takeStock(3, "stock", now) || !w.observe("remote_launcher", 5, now.Add(2*time.Millisecond)) {
		t.Fatal("a duplicate wake must revalidate stock")
	}
	w.observe("fake_sleep_0", 6, now.Add(3*time.Millisecond))
	if w.takeStock(5, "stock", now.Add(standbyStockSettle)) {
		t.Fatal("timer from earlier wake opened Home in standby")
	}
}
