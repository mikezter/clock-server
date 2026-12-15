package main

import (
	"math"

	"golang.org/x/image/font"
	"golang.org/x/image/font/sfnt"
	"golang.org/x/image/math/fixed"

	"obegraensad-sim/internal/cli"
)

// monoFont renders glyphs like FreeType's monochrome renderer as ESPHome's
// font component uses it: a pixel is set when its centre lies inside the
// outline, the bitmap starts at the floored left edge and the ceiled top edge
// of the outline, and the glyph is placed ascender - bitmap_top below y.
type monoFont struct {
	f        *sfnt.Font
	buf      sfnt.Buffer
	ppem     fixed.Int26_6
	ascender int
}

func newFont(data []byte, px int) (*monoFont, error) {
	f, err := sfnt.Parse(data)
	if err != nil {
		return nil, err
	}
	m := &monoFont{f: f, ppem: fixed.I(px)}
	met, err := f.Metrics(&m.buf, m.ppem, font.HintingNone)
	if err != nil {
		return nil, err
	}
	// FreeType ceils the scaled ascender; ESPHome falls back to the size.
	m.ascender = met.Ascent.Ceil()
	if m.ascender == 0 {
		m.ascender = px
	}
	return m, nil
}

// print draws text into rows with its top-left corner at (x, y).
func (m *monoFont) print(rows []uint16, x, y int, text string) {
	for _, r := range text {
		idx, err := m.f.GlyphIndex(&m.buf, r)
		if err != nil {
			cli.Die("glyph %q: %v", r, err)
		}
		adv, err := m.f.GlyphAdvance(&m.buf, idx, m.ppem, font.HintingFull)
		if err != nil {
			cli.Die("glyph %q: %v", r, err)
		}
		segs, err := m.f.LoadGlyph(&m.buf, idx, m.ppem, nil)
		if err != nil {
			cli.Die("glyph %q: %v", r, err)
		}
		poly := flatten(segs)
		if len(poly) > 0 {
			// Outline coordinates are 26.6 with y pointing down.
			minX, minY, maxX, maxY := math.Inf(1), math.Inf(1), math.Inf(-1), math.Inf(-1)
			for _, e := range poly {
				minX, maxX = min(minX, e.x0, e.x1), max(maxX, e.x0, e.x1)
				minY, maxY = min(minY, e.y0, e.y1), max(maxY, e.y0, e.y1)
			}
			left, top := int(math.Floor(minX)), int(math.Floor(minY))
			right, bottom := int(math.Ceil(maxX)), int(math.Ceil(maxY))
			for gy := top; gy < bottom; gy++ {
				for gx := left; gx < right; gx++ {
					if !inside(poly, float64(gx)+0.5, float64(gy)+0.5) {
						continue
					}
					px, py := x+gx, y+m.ascender+gy
					if px >= 0 && px < cli.Size && py >= 0 && py < cli.Size {
						rows[py] |= 0x8000 >> px
					}
				}
			}
		}
		x += adv.Ceil()
	}
}

type edge struct{ x0, y0, x1, y1 float64 }

// flatten turns an outline into straight edges in pixels; curves are split
// into short lines (04B03 has none, but other fonts would).
func flatten(segs sfnt.Segments) []edge {
	var out []edge
	pt := func(p fixed.Point26_6) (float64, float64) { return float64(p.X) / 64, float64(p.Y) / 64 }
	var sx, sy, cx, cy float64
	line := func(x, y float64) {
		if x != cx || y != cy {
			out = append(out, edge{cx, cy, x, y})
		}
		cx, cy = x, y
	}
	const steps = 16
	for _, s := range segs {
		switch s.Op {
		case sfnt.SegmentOpMoveTo:
			line(sx, sy) // close the previous contour
			sx, sy = pt(s.Args[0])
			cx, cy = sx, sy
		case sfnt.SegmentOpLineTo:
			line(pt(s.Args[0]))
		case sfnt.SegmentOpQuadTo:
			x0, y0 := cx, cy
			x1, y1 := pt(s.Args[0])
			x2, y2 := pt(s.Args[1])
			for i := 1; i <= steps; i++ {
				t := float64(i) / steps
				u := 1 - t
				line(u*u*x0+2*u*t*x1+t*t*x2, u*u*y0+2*u*t*y1+t*t*y2)
			}
		case sfnt.SegmentOpCubeTo:
			x0, y0 := cx, cy
			x1, y1 := pt(s.Args[0])
			x2, y2 := pt(s.Args[1])
			x3, y3 := pt(s.Args[2])
			for i := 1; i <= steps; i++ {
				t := float64(i) / steps
				u := 1 - t
				line(u*u*u*x0+3*u*u*t*x1+3*u*t*t*x2+t*t*t*x3, u*u*u*y0+3*u*u*t*y1+3*u*t*t*y2+t*t*t*y3)
			}
		}
	}
	line(sx, sy)
	return out
}

// inside reports whether (x, y) lies inside the outline (non-zero winding,
// the TrueType fill rule).
func inside(poly []edge, x, y float64) bool {
	w := 0
	for _, e := range poly {
		if (e.y0 <= y) == (e.y1 <= y) {
			continue
		}
		xi := e.x0 + (y-e.y0)*(e.x1-e.x0)/(e.y1-e.y0)
		if xi > x {
			if e.y1 > e.y0 {
				w++
			} else {
				w--
			}
		}
	}
	return w != 0
}
