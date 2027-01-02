package main

import (
	"math"
	"strconv"
)

const (
	frameW    = 160
	frameH    = 90
	frameSize = frameW * frameH * 3
)

// First side when walking clockwise from each corner.
var corners = map[string]int{"tl": top, "tr": right, "br": bottom, "bl": left}

// led is one physical LED. Index counts clockwise along its side.
type led struct{ side, index, count int }

// layout lists the LEDs in data order, starting at the DI end.
func layout(c config) []led {
	leds := make([]led, 0, c.total())
	first := corners[c.Corner]
	for n := 0; n < 4; n++ {
		s := (first + n) % 4
		if !c.Clockwise {
			s = (first + 3 - n) % 4
		}
		count := c.Sides[s].Count
		for i := 0; i < count; i++ {
			index := i
			if !c.Clockwise {
				index = count - 1 - i
			}
			leds = append(leds, led{s, index, count})
		}
	}
	return leds
}

type rgb [3]float64

// rect is the part of the frame that carries the picture.
type rect struct{ x0, y0, x1, y1 int }

// barThreshold is the brightness below which the edge of a frame counts as a
// black bar: about 10% of the full range.
const barThreshold = 25.5

// cropRect returns the picture area of the frame: black bars detected along
// the edges, then the manual crop of the settings, always leaving at least a
// fifth of each dimension.
func cropRect(c config, frame []byte) rect {
	r := rect{0, 0, frameW, frameH}
	if c.Crop && len(frame) == frameSize {
		for r.y0 < frameH/4 && rowBright(frame, r.y0) <= barThreshold {
			r.y0++
		}
		for r.y1 > 3*frameH/4 && rowBright(frame, r.y1-1) <= barThreshold {
			r.y1--
		}
		for r.x0 < frameW/4 && colBright(frame, r.x0) <= barThreshold {
			r.x0++
		}
		for r.x1 > 3*frameW/4 && colBright(frame, r.x1-1) <= barThreshold {
			r.x1--
		}
	}
	r.y0 += c.CropTop * frameH / 100
	r.y1 -= c.CropBottom * frameH / 100
	r.x0 += c.CropLeft * frameW / 100
	r.x1 -= c.CropRight * frameW / 100
	r.y0 = min(r.y0, frameH-frameH/5)
	r.y1 = max(r.y1, r.y0+frameH/5)
	r.x0 = min(r.x0, frameW-frameW/5)
	r.x1 = max(r.x1, r.x0+frameW/5)
	return r
}

// rowBright is the mean brightness of one row of the frame.
func rowBright(frame []byte, y int) (v float64) {
	row := frame[3*y*frameW : 3*(y+1)*frameW]
	for i := 0; i < len(row); i += 3 {
		v += float64(row[i]) + float64(row[i+1]) + float64(row[i+2])
	}
	return v / (3 * frameW)
}

// colBright is the mean brightness of one column of the frame.
func colBright(frame []byte, x int) (v float64) {
	for y := 0; y < frameH; y++ {
		p := frame[3*(y*frameW+x):]
		v += float64(p[0]) + float64(p[1]) + float64(p[2])
	}
	return v / (3 * frameH)
}

// sample averages the outer 10% of the picture area next to one LED.
func sample(frame []byte, r rect, l led) rgb {
	dx := max(1, (r.x1-r.x0)/10)
	dy := max(1, (r.y1-r.y0)/10)
	extent := r.x1 - r.x0
	if l.side%2 == 1 {
		extent = r.y1 - r.y0
	}
	a, b := l.index*extent/l.count, (l.index+1)*extent/l.count
	if a == b {
		b++
	}
	var x0, y0, x1, y1 int
	switch l.side {
	case top:
		x0, y0, x1, y1 = r.x0+a, r.y0, r.x0+b, r.y0+dy
	case right:
		x0, y0, x1, y1 = r.x1-dx, r.y0+a, r.x1, r.y0+b
	case bottom:
		x0, y0, x1, y1 = r.x1-b, r.y1-dy, r.x1-a, r.y1
	default:
		x0, y0, x1, y1 = r.x0, r.y1-b, r.x0+dx, r.y1-a
	}
	var sum [3]int
	for y := y0; y < y1; y++ {
		row := frame[3*(y*frameW+x0) : 3*(y*frameW+x1)]
		for i := 0; i < len(row); i += 3 {
			sum[0] += int(row[i])
			sum[1] += int(row[i+1])
			sum[2] += int(row[i+2])
		}
	}
	area := float64((x1 - x0) * (y1 - y0))
	return rgb{float64(sum[0]) / area, float64(sum[1]) / area, float64(sum[2]) / area}
}

func clamp(v float64) float64 { return max(0, min(255, v)) }

// saturate moves a colour away from (or towards) grey of the same brightness.
func saturate(c rgb, percent int) rgb {
	grey := 0.2126*c[0] + 0.7152*c[1] + 0.0722*c[2]
	k := float64(percent) / 100
	for i := range c {
		c[i] = clamp(grey + (c[i]-grey)*k)
	}
	return c
}

func parseColor(s string) rgb {
	v, _ := strconv.ParseUint(s[1:], 16, 32)
	return rgb{float64(v >> 16 & 255), float64(v >> 8 & 255), float64(v & 255)}
}

// Test colours: top red, right green, bottom blue, left yellow; first LED white.
// Same idea as the renderer's --test-sides, with the DI end marked in white so
// the corner and direction can be checked against the physical strip.
var testColors = [4]rgb{{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 200, 0}}

// adjust applies the advanced colour settings to a colour sampled from the
// picture: black floor, white cap, per-channel gain and gamma.
func (c config) adjust(v rgb) rgb {
	if c.BlackFloor > 0 && (v[0]+v[1]+v[2])/3 < float64(c.BlackFloor)/100*255 {
		return rgb{}
	}
	if c.WhiteCap < 100 {
		if m := max(v[0], v[1], v[2]); m > 0 {
			cap := float64(c.WhiteCap) / 100 * 255
			for i := range v {
				v[i] = min(v[i], v[i]*cap/m)
			}
		}
	}
	for i, g := range [3]int{c.GainR, c.GainG, c.GainB} {
		v[i] = clamp(v[i] * float64(g) / 100)
	}
	if c.Gamma > 0 && c.Gamma != 1 {
		for i := range v {
			v[i] = clamp(255 * math.Pow(v[i]/255, 1/c.Gamma))
		}
	}
	return v
}

// raw returns the colours before tuning (gamma, gains, floor, cap) so the
// drawing on the settings page can show them untouched while the strip gets
// the tuned version.
func raw(c config, leds []led, frame []byte, test bool) []rgb {
	out := make([]rgb, len(leds))
	fixed := parseColor(c.Color)
	r := cropRect(c, frame)
	for i, l := range leds {
		switch {
		case test && i == 0:
			out[i] = rgb{255, 255, 255}
		case test:
			out[i] = testColors[l.side]
		case !c.Sides[l.side].On:
		case c.Mode == "color":
			out[i] = fixed
		default:
			out[i] = saturate(sample(frame, r, l), c.Saturation)
		}
	}
	return out
}

// target returns the wanted colours before smoothing and brightness.
func target(c config, leds []led, frame []byte, test bool) []rgb {
	out := make([]rgb, len(leds))
	fixed := parseColor(c.Color)
	r := cropRect(c, frame)
	for i, l := range leds {
		switch {
		case test && i == 0:
			out[i] = rgb{255, 255, 255}
		case test:
			out[i] = testColors[l.side]
		case !c.Sides[l.side].On:
		case c.Mode == "color":
			out[i] = c.adjust(fixed)
		default:
			out[i] = c.adjust(saturate(sample(frame, r, l), c.Saturation))
		}
	}
	return out
}

func toBytes(colors []rgb, percent int) []byte {
	out := make([]byte, 0, 3*len(colors))
	for _, c := range colors {
		for _, v := range c {
			out = append(out, byte(clamp(v*float64(percent)/100)+0.5))
		}
	}
	return out
}
