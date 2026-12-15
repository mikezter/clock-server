package main

// Weather from Open-Meteo (no key, free for non-commercial use): pictogram on
// top, current temperature below, a trend dot next to it. Pictograms and the
// font live in weather-icons.json, which the Worker's /weather page shares.

import (
	_ "embed"
	"encoding/json"
	"flag"
	"fmt"
	"log"
	"math"
	"net/url"
	"strconv"
	"time"
)

//go:embed weather-icons.json
var assets []byte

var (
	icons map[string][]string // 9 rows of 16 columns
	font  = map[rune][]string{}
)

func init() {
	var a struct {
		Icons map[string][]string `json:"icons"`
		Font  map[string][]string `json:"font"`
	}
	if err := json.Unmarshal(assets, &a); err != nil {
		panic("weather-icons.json: " + err.Error())
	}
	icons = a.Icons
	for k, g := range a.Font {
		font[[]rune(k)[0]] = g
	}
}

var (
	useWeather = flag.Bool("weather", true, "show the weather between the climate frames")
	lat        = flag.Float64("lat", 52.51, "weather location latitude (default: Berlin 10243)")
	lon        = flag.Float64("lon", 13.45, "weather location longitude")
)

type weather struct {
	temp, in3h float64 // now and in about three hours, °C
	code       int     // WMO weather code
	day        bool
	at         time.Time
}

var wx *weather // last good fetch, under mu; nil = never

// fetchWeather updates wx; on failure the last value stays.
func fetchWeather() {
	q := url.Values{
		"latitude":       {strconv.FormatFloat(*lat, 'f', 2, 64)},
		"longitude":      {strconv.FormatFloat(*lon, 'f', 2, 64)},
		"current":        {"temperature_2m,weather_code,is_day"},
		"hourly":         {"temperature_2m"},
		"forecast_hours": {"4"},
		"timezone":       {"Europe/Berlin"},
	}
	resp, err := client.Get("https://api.open-meteo.com/v1/forecast?" + q.Encode())
	if err != nil {
		log.Print("weather: ", err)
		return
	}
	defer resp.Body.Close()
	if resp.StatusCode != 200 {
		log.Print("weather: ", resp.Status)
		return
	}
	var r struct {
		Current struct {
			Temp  *float64 `json:"temperature_2m"`
			Code  int      `json:"weather_code"`
			IsDay int      `json:"is_day"`
		} `json:"current"`
		Hourly struct {
			Temp []*float64 `json:"temperature_2m"`
		} `json:"hourly"`
	}
	if err := json.NewDecoder(resp.Body).Decode(&r); err != nil || r.Current.Temp == nil {
		log.Print("weather: bad response: ", err)
		return
	}
	w := weather{temp: *r.Current.Temp, code: r.Current.Code, day: r.Current.IsDay == 1, at: time.Now()}
	w.in3h = w.temp
	if len(r.Hourly.Temp) >= 4 && r.Hourly.Temp[3] != nil {
		w.in3h = *r.Hourly.Temp[3]
	}
	log.Printf("weather: %.1f °C, code %d (%s), in 3 h %.1f °C", w.temp, w.code, wmoIcon(w.code, w.day), w.in3h)
	mu.Lock()
	wx = &w
	mu.Unlock()
}

// wmoIcon maps a WMO weather code to a pictogram name.
func wmoIcon(code int, day bool) string {
	switch {
	case code <= 1 && day:
		return "sun"
	case code <= 1:
		return "moon"
	case code == 2 && day:
		return "partly_day"
	case code == 2:
		return "partly_night"
	case code == 45 || code == 48:
		return "fog"
	case code >= 51 && code <= 57:
		return "drizzle"
	case code >= 61 && code <= 67, code >= 80 && code <= 82:
		return "rain"
	case code >= 71 && code <= 77, code == 85 || code == 86:
		return "snow"
	case code >= 95:
		return "thunder"
	}
	return "cloud"
}

// weatherFrame: pictogram in rows 0..8, temperature in rows 10..14 with a dot
// one column to its right at the top (warmer in 3 h) or bottom (colder), if it
// fits; a dot bottom right when the data is old.
func weatherFrame(w weather) [16]uint16 {
	var rows [16]uint16
	for y, line := range icons[wmoIcon(w.code, w.day)] {
		for x, px := range line {
			if px == '#' {
				rows[y] |= 1 << (15 - x)
			}
		}
	}
	t := math.Round(w.temp)
	if t == 0 {
		t = 0 // no "-0"
	}
	s := fmt.Sprintf("%.0f°", t)
	tw, trend := width(s), 0
	switch d := w.in3h - w.temp; {
	case d >= 1:
		trend = 10
	case d <= -1:
		trend = 14
	}
	if trend == 0 || tw+2 > 16 {
		textAt(&rows, s, (16-tw)/2, 10)
	} else {
		x := (16 - tw - 2) / 2
		textAt(&rows, s, x, 10)
		rows[trend] |= 1 << (15 - (x + tw + 1))
	}
	if time.Since(w.at) > *staleAt {
		rows[15] |= 1
	}
	return rows
}
