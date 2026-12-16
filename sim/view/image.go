package main

import (
	"fmt"
	"image"
	"image/color"
	"image/color/palette"
	"image/draw"
	"image/gif"
	"image/png"
	"iter"
	"math"
	"os"

	"golang.org/x/image/font"
	"golang.org/x/image/font/basicfont"
	"golang.org/x/image/math/fixed"

	"obegraensad-sim/internal/cli"
)

var (
	background = color.RGBA{12, 10, 10, 255}
	// Off LEDs stay faintly visible, like the real panel's diffuser.
	ledOff = color.RGBA{30, 26, 24, 255}
)

func ledColour(v int) color.RGBA {
	if v == 0 {
		return ledOff
	}
	g := srgbLevel(v)
	return color.RGBA{uint8(40 + g*215/255), uint8(30 + g*190/255), uint8(20 + g*140/255), 255}
}

// dot is the mask of one LED's round spot in a scale x scale cell.
func dot(scale int) [][]bool {
	pad := max(1, scale/6)
	// Box [pad, scale-pad-1] inclusive, like PIL's ellipse() was given.
	c := float64(scale) / 2
	r := float64(scale-2*pad) / 2
	m := make([][]bool, scale)
	for y := range scale {
		m[y] = make([]bool, scale)
		for x := range scale {
			dx, dy := (float64(x)+0.5-c)/r, (float64(y)+0.5-c)/r
			m[y][x] = dx*dx+dy*dy <= 1
		}
	}
	return m
}

func render(lv *levels, scale int, mask [][]bool) *image.RGBA {
	img := image.NewRGBA(image.Rect(0, 0, size*scale, size*scale))
	draw.Draw(img, img.Bounds(), image.NewUniform(background), image.Point{}, draw.Src)
	for y := range size {
		for x := range size {
			c := ledColour(lv[y][x])
			for my, row := range mask {
				for mx, on := range row {
					if on {
						img.SetRGBA(x*scale+mx, y*scale+my, c)
					}
				}
			}
		}
	}
	return img
}

// paletted converts img exactly when it has at most 256 colours, otherwise
// to the nearest Plan 9 palette colours.
func paletted(img *image.RGBA) *image.Paletted {
	var pal color.Palette
	seen := map[color.RGBA]bool{}
	for i := 0; i < len(img.Pix) && len(pal) <= 256; i += 4 {
		c := color.RGBA{img.Pix[i], img.Pix[i+1], img.Pix[i+2], img.Pix[i+3]}
		if !seen[c] {
			seen[c] = true
			pal = append(pal, c)
		}
	}
	if len(pal) > 256 {
		pal = palette.Plan9
	}
	p := image.NewPaletted(img.Bounds(), pal)
	draw.Draw(p, p.Bounds(), img, image.Point{}, draw.Src)
	return p
}

func writeGIF(frames iter.Seq[frame], path string, scale int, speed float64) {
	mask := dot(scale)
	// Merge runs of identical frames: smaller file, exact timing.
	var distinct []frame
	var durations []int
	for f := range frames {
		if n := len(distinct); n > 0 && distinct[n-1].lv == f.lv {
			continue
		}
		if n := len(distinct); n > 0 {
			durations = append(durations, f.t-distinct[n-1].t)
		}
		distinct = append(distinct, f)
	}
	if len(distinct) == 0 {
		cli.Die("no frames")
	}
	lastDur := 16
	if len(durations) > 0 {
		lastDur = durations[len(durations)-1]
	}
	durations = append(durations, lastDur)

	g := &gif.GIF{LoopCount: 0}
	// GIF timing is in 10 ms steps: carry the rounding error to the next frame.
	carry, total := 0.0, 0
	for i, f := range distinct {
		want := float64(durations[i])/speed + carry
		cs := max(2, int(math.RoundToEven(want/10)))
		carry = want - float64(cs*10)
		total += durations[i]
		g.Image = append(g.Image, paletted(render(&f.lv, scale, mask)))
		g.Delay = append(g.Delay, cs)
		g.Disposal = append(g.Disposal, gif.DisposalNone)
	}
	out, err := os.Create(path)
	if err != nil {
		cli.Die("%v", err)
	}
	if err := gif.EncodeAll(out, g); err != nil {
		cli.Die("%s: %v", path, err)
	}
	if err := out.Close(); err != nil {
		cli.Die("%v", err)
	}
	fmt.Fprintf(os.Stderr, "%s: %d distinct frames, %.1f s\n", path, len(distinct), float64(total)/1000)
}

func writeSheet(frames iter.Seq[frame], path string, scale, every, cols int) {
	var picked []frame
	i := 0
	for f := range frames {
		if i%every == 0 {
			picked = append(picked, f)
		}
		i++
	}
	if len(picked) == 0 {
		cli.Die("no frames")
	}
	mask := dot(scale)
	cell := size * scale
	rows := (len(picked) + cols - 1) / cols
	sheet := image.NewRGBA(image.Rect(0, 0, cols*(cell+4), rows*(cell+16)))
	draw.Draw(sheet, sheet.Bounds(), image.NewUniform(color.Black), image.Point{}, draw.Src)
	face := basicfont.Face7x13
	d := &font.Drawer{Dst: sheet, Src: image.NewUniform(color.Gray{160}), Face: face}
	for i, f := range picked {
		x, y := (i%cols)*(cell+4), (i/cols)*(cell+16)
		img := render(&f.lv, scale, mask)
		draw.Draw(sheet, img.Bounds().Add(image.Pt(x, y)), img, image.Point{}, draw.Src)
		d.Dot = fixed.P(x+2, y+cell+2+face.Ascent)
		d.DrawString(fmt.Sprintf("%.2fs", float64(f.t)/1000))
	}
	out, err := os.Create(path)
	if err != nil {
		cli.Die("%v", err)
	}
	if err := png.Encode(out, sheet); err != nil {
		cli.Die("%s: %v", path, err)
	}
	if err := out.Close(); err != nil {
		cli.Die("%v", err)
	}
	fmt.Fprintf(os.Stderr, "%s: %d frames\n", path, len(picked))
}
