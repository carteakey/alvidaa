package main

import (
	"net"
	"strconv"
)

// WLED DRGB over UDP, port 21324 by convention: one byte per colour channel,
// led by a 2-byte header: 2 = DRGB (raw colours), then a timeout in seconds.
// While frames keep arriving the strip shows them; when they stop for the
// timeout, WLED returns to its own preset — so set that preset to solid
// black (or brightness 0) in WLED. Then "screen off" means "strip off":
// the engine keeps sending black frames for one second, then stops, and
// the preset keeps the strip dark.

const wledTimeout = 1

type wled struct{ conn *net.UDPConn }

func openWLED(host string, port int) (*wled, error) {
	addr, err := net.ResolveUDPAddr("udp4", net.JoinHostPort(host, strconv.Itoa(port)))
	if err != nil {
		return nil, err
	}
	conn, err := net.DialUDP("udp4", nil, addr)
	if err != nil {
		return nil, err
	}
	return &wled{conn}, nil
}

func (w *wled) send(colors []byte) error {
	packet := make([]byte, 2, 2+len(colors))
	packet[0], packet[1] = 2, wledTimeout
	packet = append(packet, colors...)
	_, err := w.conn.Write(packet)
	return err
}

func (w *wled) close() { w.conn.Close() }
