package main

import (
	"encoding/json"
	"strconv"
	"strings"
	"time"
)

type tvForeground struct {
	State string          `json:"statetype"`
	App   json.RawMessage `json:"appId"`
}

func appIdentifier(raw json.RawMessage) string {
	if len(raw) == 0 || len(raw) > 256 {
		return ""
	}
	if raw[0] == '"' {
		var id string
		if json.Unmarshal(raw, &id) == nil {
			return id
		}
		return ""
	}
	if _, err := strconv.ParseUint(string(raw), 10, 64); err == nil {
		return string(raw)
	}
	return ""
}

// Only the paired app catalogue can turn an unidentified application into a
// HOME target. A tuner, input, standby or settings notification owns its keys.
func (v tvForeground) screen(available map[string]bool) string {
	if v.State == "remote_launcher" {
		return "stock"
	}
	if v.State != "app" {
		return "other"
	}
	id := appIdentifier(v.App)
	switch id {
	case "arcglass-launcher":
		return "arcglass"
	case "3":
		return "youtube"
	}
	if id != "" && available[id] {
		return "app:" + id
	}
	return "other"
}

func externalApp(front string) bool {
	return front == "youtube" || strings.HasPrefix(front, "app:")
}

// A press can cross the stock notification on the two independent transports.
// Visit numbers protect both orders. Only a direct YouTube exit can use BACK.
const youtubeExitWindow = 8 * time.Second
const backDeliveryGrace = 400 * time.Millisecond

func (r *panelRoute) observeAt(front string, now time.Time) (returnFromBack bool) {
	if r.front == front {
		return false
	}
	r.exitVisit = 0
	if r.allApps && r.front == "youtube" && front == "stock" && r.armed {
		r.exitVisit, r.exitAt = r.visit, now
		if !r.backAt.IsZero() && now.Sub(r.backAt) >= 0 && now.Sub(r.backAt) <= youtubeExitWindow {
			r.exitVisit = 0
			returnFromBack = true
		}
	}
	r.backAt = time.Time{}
	r.visit++
	r.armed = r.opened && (r.allApps && externalApp(front) || r.front == "arcglass" && front == "youtube")
	r.front = front
	return returnFromBack
}

func (r *panelRoute) back(visit uint64, now time.Time) bool {
	if !r.allApps || visit == 0 {
		return false
	}
	if r.front == "youtube" && r.armed && r.visit == visit {
		r.backAt = now
		return false
	}
	if r.front == "stock" && r.exitVisit == visit && now.Sub(r.exitAt) >= 0 && now.Sub(r.exitAt) <= backDeliveryGrace {
		r.exitVisit = 0
		return true
	}
	return false
}

func visitCommand(command, kind string) (uint64, bool) {
	value, ok := strings.CutPrefix(command, kind+" ")
	if !ok {
		return 0, false
	}
	visit, err := strconv.ParseUint(value, 10, 64)
	return visit, err == nil && visit > 0
}
