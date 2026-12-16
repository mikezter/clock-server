// view: shows a frame stream live in the terminal, as an animated GIF or as a
// contact sheet.
//
// Reads the stream format from sim/README.md (stdin or a file); it does not
// care whether the frames came from animsim, sources or anything else.
//
//	sim/build/animsim --scene tetris:20 | sim/build/view --term
//	sim/build/animsim --scene rain:30   | sim/build/view --gif rain.gif
//	sim/build/sources img 3 --stream 1  | sim/build/view --sheet heart.png
package main

import (
	"bufio"
	"flag"
	"fmt"
	"io"
	"iter"
	"math"
	"os"
	"strconv"
	"strings"
	"time"

	"obegraensad-sim/internal/cli"
)

const size = cli.Size

// levels is one frame: a brightness 0..255 per LED, [y][x].
type levels [size][size]int

type frame struct {
	t  int // ms
	lv levels
}

func main() {
	fs := flag.NewFlagSet("view", flag.ExitOnError)
	fs.Usage = func() {
		fmt.Fprintln(os.Stderr, "usage: view [FILE] (--term | --gif PATH | --sheet PATH) [options]\n\nFILE is a frame stream (default: stdin).")
		fs.PrintDefaults()
	}
	term := fs.Bool("term", false, "play in the terminal in real time")
	gifPath := fs.String("gif", "", "write an animated GIF to `PATH`")
	sheetPath := fs.String("sheet", "", "write a PNG contact sheet to `PATH`")
	start := fs.Float64("start", 0, "skip frames before this second")
	end := fs.Float64("end", -1, "stop at this second")
	speed := fs.Float64("speed", 1, "playback speed factor")
	scale := fs.Int("scale", 12, "pixels per LED (gif/sheet)")
	every := fs.Int("every", 15, "sheet: take every Nth frame")
	cols := fs.Int("cols", 10, "sheet: frames per row")
	pos := cli.Parse(fs, os.Args[1:])

	modes := 0
	for _, on := range []bool{*term, *gifPath != "", *sheetPath != ""} {
		if on {
			modes++
		}
	}
	if modes != 1 || len(pos) > 1 || *speed <= 0 || *scale < 1 || *every < 1 || *cols < 1 {
		fs.Usage()
		os.Exit(2)
	}

	in := io.Reader(os.Stdin)
	if len(pos) == 1 && pos[0] != "-" {
		f, err := os.Open(pos[0])
		if err != nil {
			cli.Die("%v", err)
		}
		defer f.Close()
		in = f
	}
	frames := selectFrames(readStream(in), *start, *end)
	switch {
	case *term:
		playTerm(frames, *speed)
	case *gifPath != "":
		writeGIF(frames, *gifPath, *scale, *speed)
	default:
		writeSheet(frames, *sheetPath, *scale, *every, *cols)
	}
}

// readStream yields the frames of a stream; it dies on a malformed line.
func readStream(r io.Reader) iter.Seq[frame] {
	return func(yield func(frame) bool) {
		planes := 1
		sc := bufio.NewScanner(r)
		sc.Buffer(make([]byte, 64*1024), 1024*1024)
		for sc.Scan() {
			line := strings.TrimSpace(sc.Text())
			if line == "" {
				continue
			}
			if strings.HasPrefix(line, "#") {
				for _, field := range strings.Fields(line[1:]) {
					if v, ok := strings.CutPrefix(field, "planes="); ok {
						n, err := strconv.Atoi(v)
						if err != nil || n < 1 || n > 8 {
							cli.Die("bad header field %q", field)
						}
						planes = n
					}
				}
				continue
			}
			// Optional trailing "@N": whole-panel brightness 0..255 (PWM), e.g. a DIP transition.
			brightness := 255
			if i := strings.LastIndexByte(line, '@'); i >= 0 {
				b, err := strconv.Atoi(strings.TrimSpace(line[i+1:]))
				if err != nil {
					cli.Die("bad brightness in %q", line)
				}
				brightness, line = b, line[:i]
			}
			head, rest, _ := strings.Cut(line, " ")
			t, err := strconv.Atoi(head)
			if err != nil {
				cli.Die("bad time %q", head)
			}
			var parts []string
			if strings.TrimSpace(rest) != "" {
				parts = strings.Split(rest, "|")
			}
			if len(parts) != planes {
				cli.Die("frame at %d has %d planes, header says %d", t, len(parts), planes)
			}
			var lv levels
			// Plane 0 is the most significant bit of the brightness level.
			for p, part := range parts {
				rows := strings.Fields(part)
				if len(rows) != size {
					cli.Die("frame at %d plane %d has %d rows", t, p, len(rows))
				}
				weight := 1 << (planes - 1 - p)
				for y, s := range rows {
					row, err := strconv.ParseUint(s, 16, 16)
					if err != nil {
						cli.Die("frame at %d: bad row %q", t, s)
					}
					for x := range size {
						if row&(0x8000>>x) != 0 {
							lv[y][x] += weight
						}
					}
				}
			}
			full := 1<<planes - 1
			for y := range size {
				for x := range size {
					lv[y][x] = lv[y][x] * brightness / full
				}
			}
			if !yield(frame{t, lv}) {
				return
			}
		}
		if err := sc.Err(); err != nil {
			cli.Die("%v", err)
		}
	}
}

func selectFrames(frames iter.Seq[frame], start, end float64) iter.Seq[frame] {
	return func(yield func(frame) bool) {
		for f := range frames {
			if float64(f.t) < start*1000 {
				continue
			}
			if end >= 0 && float64(f.t) >= end*1000 {
				return
			}
			if !yield(f) {
				return
			}
		}
	}
}

// srgbLevel converts a linear BCM LED duty cycle (0..255) to an sRGB display
// value (0..255) using gamma 2.2 so dim grey levels match the real panel.
func srgbLevel(v int) int {
	if v <= 0 {
		return 0
	}
	if v >= 255 {
		return 255
	}
	return int(math.Round(math.Pow(float64(v)/255.0, 1.0/2.2) * 255.0))
}

// ansiFrame draws two LED rows per text line with upper half blocks.
func ansiFrame(lv *levels) string {
	var b strings.Builder
	for y := 0; y < size; y += 2 {
		for x := range size {
			top, bot := srgbLevel(lv[y][x]), srgbLevel(lv[y+1][x])
			fmt.Fprintf(&b, "\x1b[38;2;%d;%d;0m\x1b[48;2;%d;%d;0m▀", top, top/4, bot, bot/4)
		}
		b.WriteString("\x1b[0m\n")
	}
	return b.String()
}

func playTerm(frames iter.Seq[frame], speed float64) {
	out := bufio.NewWriter(os.Stdout)
	first := true
	var t0 int
	wall0 := time.Now()
	for f := range frames {
		if first {
			t0 = f.t
		}
		due := time.Duration(float64(f.t-t0) / speed * float64(time.Millisecond))
		time.Sleep(due - time.Since(wall0))
		if !first {
			fmt.Fprintf(out, "\x1b[%dA", size/2)
		}
		first = false
		out.WriteString(ansiFrame(&f.lv))
		if out.Flush() != nil {
			return // reader went away
		}
	}
}
