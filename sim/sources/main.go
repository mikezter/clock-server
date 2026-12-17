// sources: frame sources that do not come from a firmware animation.
//
// Writes a 16x16 bitmap as 16 rows (decimal, MSB = leftmost pixel), the
// format GET /img/<id> serves and animsim's file=PATH scene reads. With
// --stream S it writes a frame stream of S seconds instead, for view.
//
//	sources img 3                  # bitmap 3 from the Worker
//	sources clock 12:34            # the clock face as the device draws it
//	sources clock --no-time        # "--" over "--" (no NTP time yet)
//	sources img 12 --stream 2 | view --sheet x.png
//
// The clock is rasterised like ESPHome's font component does it (FreeType,
// monochrome, 04B03.ttf at size 8, offsets from the ascender) and placed like
// the display lambda: HH at (4, 0), MM at (4, 8).
package main

import (
	"bufio"
	"flag"
	"fmt"
	"io"
	"net/http"
	"os"
	"path/filepath"
	"runtime"
	"strconv"
	"strings"
	"time"

	"obegraensad-sim/internal/cli"
)

const (
	worker   = "http://clock-server.mikezter.workers.dev"
	fontSize = 8
)

const usage = `usage: sources img ID [--base URL] [--stream S]
       sources clock [HH:MM] [--no-time] [--stream S]

  img ID       bitmap from the Worker's GET /img/<id>
  clock HH:MM  the clock face (default 12:34)
`

func main() {
	if len(os.Args) < 2 {
		fmt.Fprint(os.Stderr, usage)
		os.Exit(2)
	}
	cmd := os.Args[1]
	fs := flag.NewFlagSet("sources "+cmd, flag.ExitOnError)
	stream := fs.Float64("stream", -1, "write a frame stream of `S` seconds")
	var rows []uint16
	switch cmd {
	case "img":
		base := fs.String("base", worker, "Worker `URL`")
		pos := cli.Parse(fs, os.Args[2:])
		if len(pos) != 1 {
			cli.Die("img needs one ID")
		}
		id, err := strconv.Atoi(pos[0])
		if err != nil {
			cli.Die("bad ID %q", pos[0])
		}
		rows = fetchImg(id, *base)
	case "clock":
		noTime := fs.Bool("no-time", false, "draw -- -- like before NTP sync")
		pos := cli.Parse(fs, os.Args[2:])
		hh, mm := "--", "--"
		if !*noTime {
			t := "12:34"
			if len(pos) > 0 {
				t = pos[0]
			}
			h, m, ok := strings.Cut(t, ":")
			hi, err1 := strconv.Atoi(h)
			mi, err2 := strconv.Atoi(m)
			if !ok || err1 != nil || err2 != nil {
				cli.Die("bad time %q, want HH:MM", t)
			}
			hh, mm = fmt.Sprintf("%02d", hi), fmt.Sprintf("%02d", mi)
		}
		rows = clock(hh, mm)
	default:
		fmt.Fprint(os.Stderr, usage)
		os.Exit(2)
	}

	out := bufio.NewWriter(os.Stdout)
	defer out.Flush()
	if *stream < 0 {
		for _, r := range rows {
			fmt.Fprintln(out, r)
		}
		return
	}
	fmt.Fprintln(out, "#obeg v1 size=16 planes=1 frame_ms=33")
	hex := make([]string, len(rows))
	for i, r := range rows {
		hex[i] = fmt.Sprintf("%04x", r)
	}
	frame := strings.Join(hex, " ")
	for t := 0; t < max(1, int(*stream*1000)); t += 33 {
		fmt.Fprintf(out, "%d %s\n", t, frame)
	}
}

func fetchImg(id int, base string) []uint16 {
	req, err := http.NewRequest("GET", fmt.Sprintf("%s/img/%d", base, id), nil)
	if err != nil {
		cli.Die("%v", err)
	}
	// Cloudflare answers some default User-Agents with 403.
	req.Header.Set("User-Agent", "obegraensad-sim")
	resp, err := (&http.Client{Timeout: 10 * time.Second}).Do(req)
	if err != nil {
		cli.Die("%v", err)
	}
	defer resp.Body.Close()
	body, err := io.ReadAll(resp.Body)
	if err != nil {
		cli.Die("%v", err)
	}
	if resp.StatusCode != http.StatusOK {
		cli.Die("/img/%d: %s", id, resp.Status)
	}
	fields := strings.Fields(string(body))
	if len(fields) == cli.Size+1 {
		fields = fields[:cli.Size] // the levels of a grey drawing; the simulator's bitmaps are 1 bit
	}
	if len(fields) != cli.Size {
		cli.Die("/img/%d returned %d rows", id, len(fields))
	}
	rows := make([]uint16, cli.Size)
	for i, f := range fields {
		v, err := strconv.ParseUint(f, 10, 16)
		if err != nil {
			cli.Die("/img/%d: bad row %q", id, f)
		}
		rows[i] = uint16(v)
	}
	return rows
}

func clock(hh, mm string) []uint16 {
	_, self, _, _ := runtime.Caller(0)
	path := filepath.Join(filepath.Dir(self), "..", "..", "04B03.ttf")
	if p := os.Getenv("OBEG_FONT"); p != "" {
		path = p
	}
	data, err := os.ReadFile(path)
	if err != nil {
		cli.Die("%v (set OBEG_FONT to 04B03.ttf)", err)
	}
	f, err := newFont(data, fontSize)
	if err != nil {
		cli.Die("%s: %v", path, err)
	}
	rows := make([]uint16, cli.Size)
	f.print(rows, 4, 0, hh)
	f.print(rows, 4, 8, mm)
	return rows
}
