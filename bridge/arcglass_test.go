package main

import (
	"reflect"
	"testing"
)

func TestArcGlassHomeCatalogue(t *testing.T) {
	apps := []map[string]any{
		{"appId": 8, "name": "Player", "url": "first"},
		{"appId": "2", "name": "Player", "httpIcon": "https://example.invalid/cover.png"},
		{"name": "Missing ID"},
	}
	want := []map[string]any{
		{"appId": "8", "name": "Player", "hasThumbnail": false},
		{"appId": "2", "name": "Player", "hasThumbnail": true},
	}
	if got := homeApps(apps); !reflect.DeepEqual(got, want) {
		t.Fatalf("homeApps() = %#v, want %#v", got, want)
	}
}
