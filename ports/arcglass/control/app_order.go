package main

import (
	"encoding/binary"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net"
	"net/http"
	"os"
	"slices"
	"time"
)

const stockAppOrder = "/APPS/hisenseUI_shared_data/launcher/appsSeqInfo.json"

type appOrderEdit struct {
	Section string   `json:"section"`
	Base    []string `json:"base"`
	Order   []string `json:"order"`
}

// editedapplist expects the complete sequence, including system entries absent
// from applist. The TV owns the file and performs the actual save over RemoteNow.
type stockAppPosition struct {
	AppID string `json:"appId"`
	URL   string `json:"url"`
	IsFav bool   `json:"isFav"`
}

var errOrderConflict = errors.New("The apps changed in VIDAA. Try the move again.")

func desiredAppOrder(edit appOrderEdit) ([]string, error) {
	first, end := 0, min(len(edit.Base), 6)
	switch edit.Section {
	case "dock":
	case "grid":
		first, end = end, len(edit.Base)
	default:
		return nil, errors.New("Unknown tile section")
	}
	if len(edit.Base) > 8192 || len(edit.Order) < 1 || len(edit.Order) != end-first {
		return nil, errors.New("Invalid tile order")
	}
	wanted := make(map[string]bool, len(edit.Base))
	for i, id := range edit.Base {
		if _, exists := wanted[id]; exists || len(id) == 0 || len(id) > 128 {
			return nil, errors.New("Invalid application ID")
		}
		wanted[id] = i >= first && i < end
	}
	for _, id := range edit.Order {
		if !wanted[id] {
			return nil, errors.New("Each app must stay in its section")
		}
		wanted[id] = false
	}
	desired := slices.Clone(edit.Base)
	copy(desired[first:end], edit.Order)
	return desired, nil
}

func reorderStockPositions(saved []stockAppPosition, base, desired []string) ([]stockAppPosition, error) {
	visible := make(map[string]bool, len(base))
	for _, id := range base {
		visible[id] = true
	}
	byID := make(map[string]stockAppPosition, len(saved))
	var slots []int
	var projected []string
	for index, position := range saved {
		if _, exists := byID[position.AppID]; exists || position.AppID == "" {
			return nil, errOrderConflict
		}
		byID[position.AppID] = position
		if visible[position.AppID] {
			slots = append(slots, index)
			projected = append(projected, position.AppID)
		}
	}
	if !slices.Equal(projected, base) {
		return nil, errOrderConflict
	}
	next := slices.Clone(saved)
	for i, slot := range slots {
		next[slot] = byID[desired[i]]
	}
	return next, nil
}

func readAppPositions() ([]stockAppPosition, error) {
	f, err := os.Open(stockAppOrder)
	if err != nil {
		return nil, err
	}
	defer f.Close()
	info, err := f.Stat()
	if err != nil || !info.Mode().IsRegular() || info.Size() == 0 || info.Size() > 4<<20 {
		return nil, errors.New("VIDAA's saved order is unavailable")
	}
	var result []stockAppPosition
	dec := json.NewDecoder(f)
	dec.DisallowUnknownFields()
	if err := dec.Decode(&result); err != nil || dec.Decode(new(any)) != io.EOF || len(result) == 0 {
		return nil, errors.New("VIDAA's saved order is unavailable")
	}
	return result, nil
}

// appsMu serializes these reads with the whole reorder operation.
func positionsFromChannel(conn net.Conn) ([]stockAppPosition, error) {
	if err := conn.SetDeadline(time.Now().Add(2 * time.Second)); err != nil {
		return nil, err
	}
	if _, err := conn.Write([]byte{1}); err != nil {
		return nil, err
	}
	var header [4]byte
	if _, err := io.ReadFull(conn, header[:]); err != nil {
		return nil, err
	}
	size := binary.BigEndian.Uint32(header[:])
	if size == 0 || size > 4<<20 {
		return nil, errors.New("Stock app positions unavailable")
	}
	raw := make([]byte, size)
	if _, err := io.ReadFull(conn, raw); err != nil {
		return nil, err
	}
	var positions []stockAppPosition
	if err := json.Unmarshal(raw, &positions); err != nil {
		return nil, err
	}
	return positions, nil
}

// Newly registered apps can be published before VIDAA updates its saved sequence.
// Keep existing records in place and use the paired metadata for each missing app.
func includeNewPositions(saved []stockAppPosition, apps []map[string]any) ([]stockAppPosition, error) {
	present := make(map[string]bool, len(saved))
	for _, position := range saved {
		present[position.AppID] = true
	}
	var pending []stockAppPosition
	before := make(map[string][]stockAppPosition)
	for _, app := range apps {
		id := fmt.Sprint(app["appId"])
		if app["appId"] == nil || str(app, "name") == "" {
			continue
		}
		if present[id] {
			if len(pending) > 0 {
				before[id] = pending
				pending = nil
			}
			continue
		}
		url, hasURL := app["url"].(string)
		favourite, hasFlag := app["isFav"].(bool)
		if !hasURL || !hasFlag {
			return nil, errOrderConflict
		}
		pending = append(pending, stockAppPosition{AppID: id, URL: url, IsFav: favourite})
	}
	complete := make([]stockAppPosition, 0, len(saved)+len(pending))
	for _, position := range saved {
		complete = append(complete, before[position.AppID]...)
		complete = append(complete, position)
	}
	return append(complete, pending...), nil
}

func catalogueIDs(apps []map[string]any) []string {
	rows := homeApps(apps)
	ids := make([]string, len(rows))
	for i, row := range rows {
		ids[i] = row["appId"].(string)
	}
	return ids
}

func (b *Bridge) saveAppOrder(edit appOrderEdit, desired []string) ([]map[string]any, error) {
	b.appsMu.Lock()
	defer b.appsMu.Unlock()
	current, err := b.fetchApps(4 * time.Second)
	if err != nil {
		return nil, errors.New("VIDAA's app list is unavailable")
	}
	saved, err := b.appPositions()
	if err != nil {
		return nil, errors.New("VIDAA's complete app order is unavailable")
	}
	currentIDs := catalogueIDs(current)
	if !slices.Equal(currentIDs, edit.Base) && !slices.Equal(currentIDs, desired) {
		return nil, errOrderConflict
	}
	complete, err := includeNewPositions(saved, current)
	if err != nil {
		return nil, err
	}
	positions, err := reorderStockPositions(complete, currentIDs, desired)
	if err != nil {
		return nil, err
	}
	if slices.Equal(currentIDs, desired) && slices.Equal(saved, positions) {
		return current, nil
	}
	if err := b.call("ui_service", "editedapplist", map[string]any{"sortList": positions}); err != nil {
		return nil, errors.New("The TV could not receive the move")
	}
	deadline := time.Now().Add(6 * time.Second)
	for time.Now().Before(deadline) {
		time.Sleep(120 * time.Millisecond)
		current, err = b.fetchApps(1500 * time.Millisecond)
		if err == nil && slices.Equal(catalogueIDs(current), desired) {
			persisted, readErr := b.appPositions()
			if readErr == nil && slices.Equal(persisted, positions) {
				return current, nil
			}
		}
	}
	return nil, errors.New("VIDAA did not confirm the new app order")
}

func (h *Handler) appOrder(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost || r.Header.Get("Content-Type") != "application/json" {
		http.Error(w, "A JSON POST is required", http.StatusBadRequest)
		return
	}
	var edit appOrderEdit
	dec := json.NewDecoder(http.MaxBytesReader(w, r.Body, 256<<10))
	dec.DisallowUnknownFields()
	if dec.Decode(&edit) != nil || dec.Decode(new(any)) != io.EOF {
		http.Error(w, "Invalid tile edit", http.StatusBadRequest)
		return
	}
	desired, err := desiredAppOrder(edit)
	if err != nil {
		http.Error(w, err.Error(), http.StatusBadRequest)
		return
	}
	apps, err := h.b.saveAppOrder(edit, desired)
	if err != nil {
		w.Header().Set("Content-Type", "application/json")
		if errors.Is(err, errOrderConflict) {
			w.WriteHeader(http.StatusConflict)
		} else {
			w.WriteHeader(http.StatusServiceUnavailable)
		}
		h.json(w, commandError(err))
		return
	}
	h.json(w, map[string]any{"ok": true, "apps": homeApps(apps)})
}
