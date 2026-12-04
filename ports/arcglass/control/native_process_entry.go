package main

import (
	"errors"
	"strings"
)

// The explicitly enabled native control worker has the same nobody/zero-cap
// policy as its renderer and embedded input peer. Normal HTTP-only startup is
// unchanged; no credentials or network side effects precede this check.
func validateNativeProcessStatus(raw string) error {
	seen := map[string]bool{}
	for _, line := range strings.Split(raw, "\n") {
		parts := strings.SplitN(line, ":", 2)
		if len(parts) != 2 {
			continue
		}
		key, value := parts[0], strings.TrimSpace(parts[1])
		switch key {
		case "Uid", "Gid":
			ids := strings.Fields(value)
			if len(ids) != 4 {
				return errors.New("native worker identity refused")
			}
			for _, id := range ids {
				if id != "65534" {
					return errors.New("native worker identity refused")
				}
			}
		case "Groups":
			if value != "" {
				return errors.New("native worker groups refused")
			}
		case "CapInh", "CapPrm", "CapEff", "CapAmb":
			if value == "" || strings.Trim(value, "0") != "" {
				return errors.New("native worker capabilities refused")
			}
		case "NoNewPrivs":
			if value != "1" {
				return errors.New("native worker privilege policy refused")
			}
		default:
			continue
		}
		if seen[key] {
			return errors.New("native worker duplicate credential record")
		}
		seen[key] = true
	}
	if len(seen) != 8 {
		return errors.New("native worker credentials incomplete")
	}
	return nil
}
