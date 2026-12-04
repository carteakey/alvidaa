package main

import (
	"encoding/binary"
	"errors"
	"io"
	"net"
	"reflect"
	"slices"
	"testing"
)

func TestOrderChannelReadsFreshRecords(t *testing.T) {
	client, provider := net.Pipe()
	defer client.Close()
	go func() {
		defer provider.Close()
		for _, data := range []string{`[{"appId":"first","url":"app","isFav":true}]`, `[{"appId":"second","url":"other","isFav":false}]`} {
			var request [1]byte
			if _, err := io.ReadFull(provider, request[:]); err != nil || request[0] != 1 {
				return
			}
			var header [4]byte
			binary.BigEndian.PutUint32(header[:], uint32(len(data)))
			if _, err := provider.Write(header[:]); err != nil {
				return
			}
			if _, err := io.WriteString(provider, data); err != nil {
				return
			}
		}
	}()
	for _, id := range []string{"first", "second"} {
		rows, err := positionsFromChannel(client)
		if err != nil || len(rows) != 1 || rows[0].AppID != id {
			t.Fatal(rows, err)
		}
	}
}

func TestEditKeepsSystemPositionsAndRecordMetadata(t *testing.T) {
	base := []string{"a", "b", "c", "d", "e", "f", "g", "h", "i"}
	saved := []stockAppPosition{}
	for _, id := range []string{"a", "b", "cast", "c", "d", "e", "f", "g", "media", "h", "i"} {
		saved = append(saved, stockAppPosition{AppID: id, URL: "url-" + id, IsFav: id == "a" || id == "media"})
	}
	for _, edit := range []appOrderEdit{
		{Section: "dock", Base: base, Order: []string{"b", "a", "c", "d", "e", "f"}},
		{Section: "grid", Base: base, Order: []string{"i", "g", "h"}},
	} {
		desired, err := desiredAppOrder(edit)
		if err != nil {
			t.Fatal(err)
		}
		out, err := reorderStockPositions(saved, base, desired)
		if err != nil || len(out) != len(saved) {
			t.Fatalf("merge: %v", err)
		}
		if out[2] != saved[2] || out[8] != saved[8] {
			t.Fatal("system tiles moved")
		}
		var actual []string
		for _, pos := range out {
			if !slices.Contains(saved, pos) {
				t.Fatalf("metadata changed for %s", pos.AppID)
			}
			if slices.Contains(base, pos.AppID) {
				actual = append(actual, pos.AppID)
			}
		}
		if !reflect.DeepEqual(actual, desired) {
			t.Fatal(actual, desired)
		}
	}
	changed := slices.Clone(base)
	changed[0], changed[2] = changed[2], changed[0]
	if _, err := reorderStockPositions(saved, changed, base); !errors.Is(err, errOrderConflict) {
		t.Fatal("stale edit accepted")
	}
}

func TestMoveStaysWithinItsSection(t *testing.T) {
	base := []string{"1", "2", "3", "4", "5", "6", "7", "8"}
	for _, edit := range []appOrderEdit{
		{Section: "grid", Base: base, Order: []string{"1", "8"}},
		{Section: "grid", Base: base, Order: []string{"8", "8"}},
		{Section: "dock", Base: base, Order: []string{"7", "6", "5", "4", "3", "2"}},
		{Section: "dock", Base: []string{"1", "1"}, Order: []string{"1", "1"}},
		{Section: "other", Base: base, Order: base},
	} {
		if _, err := desiredAppOrder(edit); err == nil {
			t.Fatal("unexpected success", edit)
		}
	}
}

func TestNewlyInstalledAppRetainsItsPublishedPosition(t *testing.T) {
	saved := []stockAppPosition{{AppID: "browser"}, {AppID: "media"}, {AppID: "kids"}}
	apps := []map[string]any{{"appId": "browser", "name": "Browser"}, {"appId": "weather", "name": "Weather", "url": "weather", "isFav": true}, {"appId": "kids", "name": "Kids"}}
	got, err := includeNewPositions(saved, apps)
	wanted := []stockAppPosition{saved[0], saved[1], {AppID: "weather", URL: "weather", IsFav: true}, saved[2]}
	if err != nil || !slices.Equal(got, wanted) {
		t.Fatal(got, err)
	}
}
