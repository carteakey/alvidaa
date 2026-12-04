package main

import (
	"strings"
	"testing"
)

func TestNativeProcessRequiresCompleteNobodyZeroCapabilityAndNNP(t *testing.T) {
	good := "Name:\tcontrol\nUid:\t65534 65534 65534 65534\nGid:\t65534 65534 65534 65534\nGroups:\t\nCapInh:\t0000000000000000\nCapPrm:\t0000000000000000\nCapEff:\t0000000000000000\nCapAmb:\t0000000000000000\nNoNewPrivs:\t1\n"
	if err := validateNativeProcessStatus(good); err != nil {
		t.Fatal(err)
	}
	for _, replacement := range [][2]string{{"Uid:\t65534 65534 65534 65534", "Uid:\t0 0 0 0"}, {"Gid:\t65534 65534 65534 65534", "Gid:\t65534 65534 0 65534"}, {"Groups:\t", "Groups:\t0"}, {"CapEff:\t0000000000000000", "CapEff:\t0000000000000001"}, {"CapAmb:\t0000000000000000", "CapAmb:\t"}, {"NoNewPrivs:\t1", "NoNewPrivs:\t0"}, {"NoNewPrivs:\t1\n", ""}, {"Uid:\t65534 65534 65534 65534", "Uid:\t65534"}} {
		if validateNativeProcessStatus(strings.Replace(good, replacement[0], replacement[1], 1)) == nil {
			t.Fatal("unsafe native process status accepted")
		}
	}
	if validateNativeProcessStatus(good+"NoNewPrivs:\t1\n") == nil {
		t.Fatal("duplicate credential field accepted")
	}
}
