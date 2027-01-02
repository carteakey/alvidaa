package main

import (
	"encoding/json"
	"errors"
	"fmt"
	"net"
	"os"
	"path/filepath"
	"regexp"
	"strings"
)

const (
	maxPerSide = 150
	maxTotal   = 300 // must not exceed ALVIDAA_LED_COUNT in the board firmware
)

// Sides are in clockwise order as seen from the front of the TV.
const (
	top = iota
	right
	bottom
	left
)

type side struct {
	Count int  `json:"count"` // LEDs glued on this side
	On    bool `json:"on"`    // off keeps the LEDs in the count but dark
}

type config struct {
	On          bool    `json:"on"`
	Output      string  `json:"output"` // "serial" (USB board) or "wled" (Wi-Fi strip)
	WLEDIP      string  `json:"wledIp"`
	WLEDPort    int     `json:"wledPort"`
	SerialPath  string  `json:"serialPath"` // serial: empty looks for a CH341 board
	Mode        string  `json:"mode"`       // "screen", "color" or "music"
	Color       string  `json:"color"`
	Style       string  `json:"style"`       // music: "picture", "pulse", "spectrum" or "disco"
	Sensitivity int     `json:"sensitivity"` // music, percent
	Delay       int     `json:"delay"`       // music, milliseconds; negative is earlier
	Brightness  int     `json:"brightness"`  // percent
	Saturation  int     `json:"saturation"`  // percent, 100 leaves colours unchanged
	Smoothing   int     `json:"smoothing"`   // percent of the previous frame kept
	Crop        bool    `json:"crop"`        // detect and skip black bars automatically
	CropTop     int     `json:"cropTop"`     // manual crop, percent of the frame
	CropRight   int     `json:"cropRight"`
	CropBottom  int     `json:"cropBottom"`
	CropLeft    int     `json:"cropLeft"`
	Gamma       float64 `json:"gamma"`      // 0.5..2.5, 1 leaves the colours unchanged
	BlackFloor  int     `json:"blackFloor"` // percent of 255, LEDs below stay dark
	WhiteCap    int     `json:"whiteCap"`   // percent of 255, peaks are scaled to it
	GainR       int     `json:"gainR"`      // per-channel strip colour correction, percent
	GainG       int     `json:"gainG"`
	GainB       int     `json:"gainB"`
	Sides       [4]side `json:"sides"`     // top, right, bottom, left
	Corner      string  `json:"corner"`    // where the DI end is: tl, tr, br, bl
	Clockwise   bool    `json:"clockwise"` // seen from the front
	Lan         bool    `json:"lan"`       // LAN access to the settings page (bind address)
}

func defaults() config {
	return config{
		On: true, Mode: "screen", Color: "#ffa050", Style: "picture", Sensitivity: 100,
		Brightness: 50, Saturation: 100, Smoothing: 50, Gamma: 1,
		WhiteCap: 100, GainR: 100, GainG: 100, GainB: 100,
		Sides:  [4]side{{28, true}, {16, true}, {30, true}, {16, true}},
		Corner: "tl", Clockwise: true,
		Lan: true,
		Output: "serial", WLEDPort: 21324,
	}
}

var colorPattern = regexp.MustCompile(`^#[0-9a-fA-F]{6}$`)

func (c config) validate() error {
	in := func(name string, v, lo, hi int) error {
		if v < lo || v > hi {
			return fmt.Errorf("%s must be %d..%d", name, lo, hi)
		}
		return nil
	}
	errs := []error{
		in("brightness", c.Brightness, 1, 100),
		in("saturation", c.Saturation, 0, 200),
		in("smoothing", c.Smoothing, 0, 90),
		in("crop top", c.CropTop, 0, 50),
		in("crop right", c.CropRight, 0, 50),
		in("crop bottom", c.CropBottom, 0, 50),
		in("crop left", c.CropLeft, 0, 50),
		in("black floor", c.BlackFloor, 0, 100),
		in("white cap", c.WhiteCap, 0, 100),
		in("gain red", c.GainR, 0, 300),
		in("gain green", c.GainG, 0, 300),
		in("gain blue", c.GainB, 0, 300),
		in("sensitivity", c.Sensitivity, 20, 200),
		in("delay", c.Delay, -200, 400),
		in("total LEDs", c.total(), 0, maxTotal),
	}
	if c.Gamma < 0.5 || c.Gamma > 2.5 {
		errs = append(errs, errors.New("gamma must be 0.5..2.5"))
	}
	for _, s := range c.Sides {
		errs = append(errs, in("LEDs on one side", s.Count, 0, maxPerSide))
	}
	if c.Mode != "screen" && c.Mode != "color" && c.Mode != "music" {
		errs = append(errs, errors.New("unknown mode"))
	}
	if c.Style != "picture" && c.Style != "pulse" && c.Style != "spectrum" && c.Style != "disco" {
		errs = append(errs, errors.New("unknown music style"))
	}
	if !colorPattern.MatchString(c.Color) {
		errs = append(errs, errors.New("colour must be #rrggbb"))
	}
	if _, ok := corners[c.Corner]; !ok {
		errs = append(errs, errors.New("unknown corner"))
	}
	if c.Output != "serial" && c.Output != "wled" {
		errs = append(errs, errors.New("output must be serial or wled"))
	}
	if c.WLEDPort < 1 || c.WLEDPort > 65535 {
		errs = append(errs, errors.New("wledPort must be 1..65535"))
	}
	if c.WLEDIP != "" && net.ParseIP(c.WLEDIP) == nil {
		errs = append(errs, errors.New("wledIp must be an IPv4 address"))
	}
	if c.SerialPath != "" && !strings.HasPrefix(c.SerialPath, "/dev/") {
		errs = append(errs, errors.New("serialPath must be under /dev"))
	}
	return errors.Join(errs...)
}

func (c config) total() (n int) {
	for _, s := range c.Sides {
		n += s.Count
	}
	return n
}

// loadConfig falls back to the defaults, so a damaged file cannot stop the app.
func loadConfig(path string) (config, error) {
	c := defaults()
	data, err := os.ReadFile(path)
	if errors.Is(err, os.ErrNotExist) {
		return c, nil
	}
	if err == nil {
		err = json.Unmarshal(data, &c)
	}
	if err == nil {
		err = c.validate()
	}
	if err != nil {
		return defaults(), err
	}
	return c, nil
}

// loadSetup returns the strip setup saved previously, merged into the config:
// corner, clockwise direction, LED counts per side and which sides are on.
// Nothing served by the settings page can overwrite it: only /api/setup does.
// A fresh install has no setup file yet; the layout that tv-deploy.sh wrote
// into the main settings file is the setup in that case (not the defaults).
func loadSetup(path string) config {
	s := defaults()
	data, err := os.ReadFile(strings.TrimSuffix(path, ".json") + "-setup.json")
	if err != nil {
		if c, cerr := loadConfig(path); cerr == nil {
			return c
		}
		return defaults()
	}
	if json.Unmarshal(data, &s) != nil {
		if c, cerr := loadConfig(path); cerr == nil {
			return c
		}
		return defaults()
	}
	return s
}

func (c config) save(path string) error {
	data, err := json.MarshalIndent(c, "", "  ")
	if err != nil {
		return err
	}
	f, err := os.CreateTemp(filepath.Dir(path), ".config-*")
	if err != nil {
		return err
	}
	defer os.Remove(f.Name())
	_, err = f.Write(append(data, '\n'))
	err = errors.Join(err, f.Sync(), f.Close())
	if err != nil {
		return err
	}
	return os.Rename(f.Name(), path)
}
