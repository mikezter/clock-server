package main

import (
	"encoding/binary"
	"testing"
	"time"
)

func TestEncodePacket(t *testing.T) {
	pkt := EncodePacket(ActionRotateCW, 0x1234)
	if pkt[0] != 'O' || pkt[1] != 'G' {
		t.Fatalf("bad magic: %x %x", pkt[0], pkt[1])
	}
	if pkt[2] != 1 {
		t.Fatalf("bad version: %d", pkt[2])
	}
	if Action(pkt[3]) != ActionRotateCW {
		t.Fatalf("bad action: %x", pkt[3])
	}
	if got := binary.LittleEndian.Uint16(pkt[4:6]); got != 0x1234 {
		t.Fatalf("bad seq: %x", got)
	}
}

func TestButtonMappings(t *testing.T) {
	m := NewMapper(AxisRange{0, 255}, AxisRange{0, 255})
	now := time.Unix(1000, 0)
	cases := []struct {
		code uint16
		want Action
	}{
		{btnTL, ActionSelectTetris},
		{btnTR, ActionSelectSnake},
		{btnMode, ActionSelectClock},
		{btnSouth, ActionRotateCW},
		{btnNorth, ActionRotateCCW},
		{btnWest, ActionHardDrop},
		{btnStart, ActionRestart},
	}
	for _, tc := range cases {
		got := m.HandleEvent(evKey, tc.code, 1, now)
		if len(got) != 1 || got[0] != tc.want {
			t.Fatalf("code 0x%x: got %v, want [%v]", tc.code, got, tc.want)
		}
		// Release (0) and kernel repeat (2) must produce nothing.
		if rel := m.HandleEvent(evKey, tc.code, 0, now); len(rel) != 0 {
			t.Fatalf("release produced %v", rel)
		}
		if rep := m.HandleEvent(evKey, tc.code, 2, now); len(rep) != 0 {
			t.Fatalf("kernel repeat produced %v", rep)
		}
	}
}

func TestDASAndARR(t *testing.T) {
	m := NewMapper(AxisRange{0, 255}, AxisRange{0, 255})
	t0 := time.Unix(1000, 0)

	got := m.HandleEvent(evAbs, absHat0X, -1, t0)
	if len(got) != 1 || got[0] != ActionLeft {
		t.Fatalf("press left: got %v", got)
	}

	// Before DAS (150 ms): no repeat.
	if r := m.Tick(t0.Add(150 * time.Millisecond)); len(r) != 0 {
		t.Fatalf("before DAS: got %v", r)
	}
	// At DAS (160 ms): first repeat.
	if r := m.Tick(t0.Add(160 * time.Millisecond)); len(r) != 1 || r[0] != ActionLeft {
		t.Fatalf("at DAS: got %v", r)
	}
	// After ARR (215 ms): second repeat.
	if r := m.Tick(t0.Add(215 * time.Millisecond)); len(r) != 1 || r[0] != ActionLeft {
		t.Fatalf("at ARR: got %v", r)
	}

	// Release stops repeats.
	m.HandleEvent(evAbs, absHat0X, 0, t0.Add(220*time.Millisecond))
	if r := m.Tick(t0.Add(300 * time.Millisecond)); len(r) != 0 {
		t.Fatalf("after release: got %v", r)
	}
}

func TestUpNeverRepeatsButSendsKeepalive(t *testing.T) {
	m := NewMapper(AxisRange{0, 255}, AxisRange{0, 255})
	t0 := time.Unix(1000, 0)

	got := m.HandleEvent(evAbs, absHat0Y, -1, t0)
	if len(got) != 1 || got[0] != ActionUp {
		t.Fatalf("press up: got %v", got)
	}
	if r := m.Tick(t0.Add(200 * time.Millisecond)); len(r) != 0 {
		t.Fatalf("up must not auto-repeat at 200ms: got %v", r)
	}
	if r := m.Tick(t0.Add(1000 * time.Millisecond)); len(r) != 1 || r[0] != ActionKeepalive {
		t.Fatalf("up held 1s should emit KEEPALIVE: got %v", r)
	}
}

func TestStickHysteresisAndDiagonalUpGuard(t *testing.T) {
	m := NewMapper(AxisRange{0, 255}, AxisRange{0, 255})
	t0 := time.Unix(1000, 0)

	// Push stick diagonally right + up (X=+0.8, Y=-0.85): Right fires, Up must NOT fire!
	m.HandleEvent(evAbs, absX, 230, t0)
	got := m.HandleEvent(evAbs, absY, 20, t0)
	for _, a := range got {
		if a == ActionUp {
			t.Fatalf("diagonal right+up should not trigger Up/HardDrop")
		}
	}

	// Return X to center, then push straight Up (Y=10 -> normY ~ -0.92): Up fires!
	m.HandleEvent(evAbs, absX, 128, t0.Add(10*time.Millisecond))
	m.HandleEvent(evAbs, absY, 128, t0.Add(20*time.Millisecond))
	got = m.HandleEvent(evAbs, absY, 10, t0.Add(30*time.Millisecond))
	if len(got) != 1 || got[0] != ActionUp {
		t.Fatalf("clean straight up should trigger ActionUp, got %v", got)
	}
}
