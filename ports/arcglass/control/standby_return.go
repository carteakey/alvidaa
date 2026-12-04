package main

import "time"

// Standby is a TV power transition, independent of an ordinary HOME press.
// Only live UI notifications from the current paired connection enter this policy.
const standbyWakeWindow = 8 * time.Second
const standbyStockSettle = 350 * time.Millisecond

type standbyReturn struct {
	asleep     bool
	wakingAt   time.Time
	stockVisit uint64
}

func (s *standbyReturn) observe(state string, visit uint64, now time.Time) bool {
	switch state {
	case "fake_sleep_0":
		*s = standbyReturn{asleep: true}
	case "fake_sleep_1":
		if s.asleep {
			*s = standbyReturn{wakingAt: now}
		} else if !s.wakingAt.IsZero() {
			// Duplicate wake reports can interleave with stock on the two
			// subscribed topics. Wait for a fresh, settled stock visit.
			s.stockVisit = 0
		}
	case "remote_launcher":
		// Stock can appear while VIDAA is putting an app to sleep.
		if s.wakingAt.IsZero() || s.stockVisit != 0 || visit == 0 {
			return false
		}
		if elapsed := now.Sub(s.wakingAt); elapsed < 0 || elapsed > standbyWakeWindow {
			*s = standbyReturn{}
			return false
		}
		s.stockVisit = visit
		return true
	default:
		// A real app, input, setting, cast or unknown destination owns the screen.
		*s = standbyReturn{}
	}
	return false
}

func (s *standbyReturn) takeStock(visit uint64, front string, now time.Time) bool {
	if visit == 0 || s.stockVisit != visit {
		return false
	}
	elapsed := now.Sub(s.wakingAt)
	*s = standbyReturn{}
	return front == "stock" && elapsed >= 0 && elapsed <= standbyWakeWindow
}
