package main

import (
	"encoding/binary"
	"time"
)

// Wire protocol constants (must match components/game_input/game_input.h).
const (
	packetMagic0  = 'O'
	packetMagic1  = 'G'
	packetVersion = 1
	packetSize    = 6

	tetrisImageID = 9
	snakeImageID  = 10
)

type Action uint8

const (
	ActionNone         Action = 0x00
	ActionLeft         Action = 0x01
	ActionRight        Action = 0x02
	ActionUp           Action = 0x03
	ActionDown         Action = 0x04
	ActionRotateCW     Action = 0x05
	ActionRotateCCW    Action = 0x06
	ActionHardDrop     Action = 0x07
	ActionRestart      Action = 0x08
	ActionKeepalive    Action = 0x09
	ActionSelectTetris Action = 0x10
	ActionSelectSnake  Action = 0x11
	ActionSelectClock  Action = 0x12
)

func (a Action) String() string {
	switch a {
	case ActionLeft:
		return "LEFT"
	case ActionRight:
		return "RIGHT"
	case ActionUp:
		return "UP"
	case ActionDown:
		return "DOWN"
	case ActionRotateCW:
		return "ROTATE_CW"
	case ActionRotateCCW:
		return "ROTATE_CCW"
	case ActionHardDrop:
		return "HARD_DROP"
	case ActionRestart:
		return "RESTART"
	case ActionKeepalive:
		return "KEEPALIVE"
	case ActionSelectTetris:
		return "SELECT_TETRIS"
	case ActionSelectSnake:
		return "SELECT_SNAKE"
	case ActionSelectClock:
		return "SELECT_CLOCK"
	default:
		return "NONE"
	}
}

// EncodePacket formats a 6-byte little-endian controller datagram.
func EncodePacket(action Action, seq uint16) [packetSize]byte {
	var pkt [packetSize]byte
	pkt[0] = packetMagic0
	pkt[1] = packetMagic1
	pkt[2] = packetVersion
	pkt[3] = byte(action)
	binary.LittleEndian.PutUint16(pkt[4:6], seq)
	return pkt
}

// Linux input event types & standard DS4 (hid-playstation/hid-sony) codes.
const (
	evKey = 0x01
	evAbs = 0x03

	absX     = 0x00
	absY     = 0x01
	absHat0X = 0x10
	absHat0Y = 0x11

	btnSouth = 0x130 // Cross
	btnEast  = 0x131 // Circle
	btnNorth = 0x133 // Triangle
	btnWest  = 0x134 // Square
	btnTL    = 0x136 // L1
	btnTR    = 0x137 // R1
	btnStart = 0x13b // Options
	btnMode  = 0x13c // PS
)

// DAS/ARR and hysteresis parameters tuned for 16x16 Tetris & Snake.
const (
	dasDelay       = 160 * time.Millisecond
	arrLR          = 55 * time.Millisecond
	arrDown        = 50 * time.Millisecond
	upKeepalive    = 1000 * time.Millisecond
	stickEnterLRD  = 0.55
	stickRelease   = 0.35
	stickEnterUp   = 0.78 // stricter so diagonal L/R push won't accidentally hard-drop
	stickReleaseUp = 0.50
	stickUpMaxX    = 0.45
)

type AxisRange struct {
	Min int32
	Max int32
}

func (r AxisRange) Normalize(v int32) float64 {
	if r.Max <= r.Min {
		return 0
	}
	mid := float64(r.Min+r.Max) / 2.0
	half := float64(r.Max-r.Min) / 2.0
	n := (float64(v) - mid) / half
	if n < -1.0 {
		return -1.0
	}
	if n > 1.0 {
		return 1.0
	}
	return n
}

type holdState struct {
	held    bool
	nextDue time.Time
}

// Mapper turns raw Linux evdev button/axis events into discrete game actions
// with stick hysteresis and DAS/ARR repeat.
type Mapper struct {
	rangeX AxisRange
	rangeY AxisRange
	normX  float64
	normY  float64

	dpadX int32
	dpadY int32

	stickL, stickR, stickU, stickD bool

	holdL holdState
	holdR holdState
	holdU holdState
	holdD holdState
}

func NewMapper(rangeX, rangeY AxisRange) *Mapper {
	if rangeX.Max <= rangeX.Min {
		rangeX = AxisRange{Min: 0, Max: 255}
	}
	if rangeY.Max <= rangeY.Min {
		rangeY = AxisRange{Min: 0, Max: 255}
	}
	return &Mapper{rangeX: rangeX, rangeY: rangeY}
}

// HandleEvent processes one evdev event and returns any immediate actions.
func (m *Mapper) HandleEvent(evType, code uint16, value int32, now time.Time) []Action {
	switch evType {
	case evKey:
		if value != 1 { // only act on press (ignore release=0 and kernel autorepeat=2)
			return nil
		}
		switch code {
		case btnTL:
			return []Action{ActionSelectTetris}
		case btnTR:
			return []Action{ActionSelectSnake}
		case btnMode:
			return []Action{ActionSelectClock}
		case btnSouth:
			return []Action{ActionRotateCW}
		case btnNorth:
			return []Action{ActionRotateCCW}
		case btnWest:
			return []Action{ActionHardDrop}
		case btnStart:
			return []Action{ActionRestart}
		}
		return nil

	case evAbs:
		switch code {
		case absHat0X:
			m.dpadX = value
		case absHat0Y:
			m.dpadY = value
		case absX:
			m.normX = m.rangeX.Normalize(value)
		case absY:
			m.normY = m.rangeY.Normalize(value)
		default:
			return nil
		}
		m.updateStickBooleans()
		return m.reconcileDirections(now)
	}
	return nil
}

func (m *Mapper) updateStickBooleans() {
	if m.stickL {
		m.stickL = m.normX < -stickRelease
	} else {
		m.stickL = m.normX <= -stickEnterLRD
	}
	if m.stickR {
		m.stickR = m.normX > stickRelease
	} else {
		m.stickR = m.normX >= stickEnterLRD
	}
	if m.stickD {
		m.stickD = m.normY > stickRelease
	} else {
		m.stickD = m.normY >= stickEnterLRD
	}
	absX := m.normX
	if absX < 0 {
		absX = -absX
	}
	if m.stickU {
		m.stickU = m.normY < -stickReleaseUp
	} else {
		m.stickU = m.normY <= -stickEnterUp && absX <= stickUpMaxX
	}
}

func (m *Mapper) reconcileDirections(now time.Time) []Action {
	wantL := m.dpadX < 0 || m.stickL
	wantR := m.dpadX > 0 || m.stickR
	if wantL && wantR {
		wantL, wantR = false, false
	}
	wantU := m.dpadY < 0 || m.stickU
	wantD := m.dpadY > 0 || m.stickD
	if wantU && wantD {
		wantU, wantD = false, false
	}

	var out []Action
	if updateHold(&m.holdL, wantL, now, dasDelay) {
		out = append(out, ActionLeft)
	}
	if updateHold(&m.holdR, wantR, now, dasDelay) {
		out = append(out, ActionRight)
	}
	if updateHold(&m.holdD, wantD, now, dasDelay) {
		out = append(out, ActionDown)
	}
	if updateHold(&m.holdU, wantU, now, upKeepalive) {
		out = append(out, ActionUp)
	}
	return out
}

func updateHold(h *holdState, want bool, now time.Time, initialDelay time.Duration) bool {
	if want && !h.held {
		h.held = true
		h.nextDue = now.Add(initialDelay)
		return true
	}
	if !want {
		h.held = false
	}
	return false
}

// Tick emits DAS/ARR repeats (Left/Right/Down) and Up keepalives for held inputs.
func (m *Mapper) Tick(now time.Time) []Action {
	var out []Action
	if m.holdL.held && !now.Before(m.holdL.nextDue) {
		out = append(out, ActionLeft)
		m.holdL.nextDue = now.Add(arrLR)
	}
	if m.holdR.held && !now.Before(m.holdR.nextDue) {
		out = append(out, ActionRight)
		m.holdR.nextDue = now.Add(arrLR)
	}
	if m.holdD.held && !now.Before(m.holdD.nextDue) {
		out = append(out, ActionDown)
		m.holdD.nextDue = now.Add(arrDown)
	}
	if m.holdU.held && !now.Before(m.holdU.nextDue) {
		// Never repeat UP (avoids multi-hard-drop in Tetris), but keep Snake manual mode alive.
		out = append(out, ActionKeepalive)
		m.holdU.nextDue = now.Add(upKeepalive)
	}
	return out
}

func (m *Mapper) AnyHeld() bool {
	return m.holdL.held || m.holdR.held || m.holdU.held || m.holdD.held
}
