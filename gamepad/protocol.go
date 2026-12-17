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

	tetrisImageID    = 9
	snakeImageID     = 10
	breakoutImageID  = 18
	pongImageID      = 19
	caveFlyerImageID = 20
	invadersImageID  = 21
	game2048ImageID  = 22
)

type Action uint8

const (
	ActionNone            Action = 0x00
	ActionLeft            Action = 0x01
	ActionRight           Action = 0x02
	ActionUp              Action = 0x03
	ActionDown            Action = 0x04
	ActionRotateCW        Action = 0x05
	ActionRotateCCW       Action = 0x06
	ActionHardDrop        Action = 0x07
	ActionRestart         Action = 0x08
	ActionKeepalive       Action = 0x09
	ActionP2Up            Action = 0x0A
	ActionP2Down          Action = 0x0B
	ActionUpHold          Action = 0x0C
	ActionSelectTetris    Action = 0x10
	ActionSelectSnake     Action = 0x11
	ActionSelectClock     Action = 0x12
	ActionSelectBreakout  Action = 0x13
	ActionSelectPong      Action = 0x14
	ActionSelectCaveFlyer Action = 0x15
	ActionSelectInvaders  Action = 0x16
	ActionSelect2048      Action = 0x17
)

type gameEntry struct {
	action Action
	img    int
	name   string
}

var gameRoster = []gameEntry{
	{ActionSelectTetris, tetrisImageID, "Tetris"},
	{ActionSelectSnake, snakeImageID, "Snake"},
	{ActionSelectBreakout, breakoutImageID, "Breakout"},
	{ActionSelectPong, pongImageID, "Pong"},
	{ActionSelectCaveFlyer, caveFlyerImageID, "Cave Flyer"},
	{ActionSelectInvaders, invadersImageID, "Space Invaders"},
	{ActionSelect2048, game2048ImageID, "2048"},
}

func gameForSelectAction(a Action) (gameEntry, bool) {
	for _, g := range gameRoster {
		if g.action == a {
			return g, true
		}
	}
	return gameEntry{}, false
}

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
	case ActionP2Up:
		return "P2_UP"
	case ActionP2Down:
		return "P2_DOWN"
	case ActionUpHold:
		return "UP_HOLD"
	case ActionSelectTetris:
		return "SELECT_TETRIS"
	case ActionSelectSnake:
		return "SELECT_SNAKE"
	case ActionSelectClock:
		return "SELECT_CLOCK"
	case ActionSelectBreakout:
		return "SELECT_BREAKOUT"
	case ActionSelectPong:
		return "SELECT_PONG"
	case ActionSelectCaveFlyer:
		return "SELECT_CAVE_FLYER"
	case ActionSelectInvaders:
		return "SELECT_INVADERS"
	case ActionSelect2048:
		return "SELECT_2048"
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
	absRY    = 0x04 // Right Stick Y (2P Pong)
	absHat0X = 0x10
	absHat0Y = 0x11

	btnSouth  = 0x130 // Cross
	btnEast   = 0x131 // Circle
	btnNorth  = 0x133 // Triangle
	btnWest   = 0x134 // Square
	btnTL     = 0x136 // L1 -> Tetris
	btnTR     = 0x137 // R1 -> Snake
	btnTL2    = 0x138 // L2 -> Prev game
	btnTR2    = 0x139 // R2 -> Next game
	btnSelect = 0x13a // Share -> Next game
	btnStart  = 0x13b // Options -> Restart
	btnMode   = 0x13c // PS -> Clock
)

// DAS/ARR and hysteresis parameters tuned across all 7 playable games.
const (
	dasDelay       = 160 * time.Millisecond
	dasUpHold      = 120 * time.Millisecond
	dasP2          = 100 * time.Millisecond
	arrLR          = 55 * time.Millisecond
	arrDown        = 50 * time.Millisecond
	arrUpHold      = 50 * time.Millisecond
	arrP2          = 50 * time.Millisecond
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
// with stick hysteresis, DAS/ARR repeat, L2/R2/Share cycling, and P2 Right Stick.
type Mapper struct {
	rangeX  AxisRange
	rangeY  AxisRange
	rangeRY AxisRange
	normX   float64
	normY   float64
	normRY  float64

	dpadX int32
	dpadY int32

	stickL, stickR, stickU, stickD bool
	stickP2U, stickP2D             bool

	holdL   holdState
	holdR   holdState
	holdU   holdState
	holdD   holdState
	holdP2U holdState
	holdP2D holdState

	gameIdx int // -1 = clock/none, 0..len(gameRoster)-1
}

func NewMapper(rangeX, rangeY, rangeRY AxisRange) *Mapper {
	if rangeX.Max <= rangeX.Min {
		rangeX = AxisRange{Min: 0, Max: 255}
	}
	if rangeY.Max <= rangeY.Min {
		rangeY = AxisRange{Min: 0, Max: 255}
	}
	if rangeRY.Max <= rangeRY.Min {
		rangeRY = AxisRange{Min: 0, Max: 255}
	}
	return &Mapper{rangeX: rangeX, rangeY: rangeY, rangeRY: rangeRY, gameIdx: -1}
}

// HandleEvent processes one evdev event and returns any immediate actions.
func (m *Mapper) HandleEvent(evType, code uint16, value int32, now time.Time) []Action {
	switch evType {
	case evKey:
		if value != 1 { // only act on press (ignore release=0 and kernel autorepeat=2)
			return nil
		}
		switch code {
		case btnTL: // L1 -> Tetris
			m.gameIdx = 0
			return []Action{ActionSelectTetris}
		case btnTR: // R1 -> Snake
			m.gameIdx = 1
			return []Action{ActionSelectSnake}
		case btnTL2: // L2 -> Prev game
			if m.gameIdx < 0 {
				m.gameIdx = len(gameRoster) - 1
			} else {
				m.gameIdx = (m.gameIdx - 1 + len(gameRoster)) % len(gameRoster)
			}
			return []Action{gameRoster[m.gameIdx].action}
		case btnTR2, btnSelect: // R2 / Share -> Next game
			if m.gameIdx < 0 {
				m.gameIdx = 0
			} else {
				m.gameIdx = (m.gameIdx + 1) % len(gameRoster)
			}
			return []Action{gameRoster[m.gameIdx].action}
		case btnMode: // PS -> Clock
			m.gameIdx = -1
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
		case absRY:
			m.normRY = m.rangeRY.Normalize(value)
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

	if m.stickP2U {
		m.stickP2U = m.normRY < -stickRelease
	} else {
		m.stickP2U = m.normRY <= -stickEnterLRD
	}
	if m.stickP2D {
		m.stickP2D = m.normRY > stickRelease
	} else {
		m.stickP2D = m.normRY >= stickEnterLRD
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
	if updateHold(&m.holdU, wantU, now, dasUpHold) {
		out = append(out, ActionUp)
	}
	if updateHold(&m.holdP2U, m.stickP2U && !m.stickP2D, now, dasP2) {
		out = append(out, ActionP2Up)
	}
	if updateHold(&m.holdP2D, m.stickP2D && !m.stickP2U, now, dasP2) {
		out = append(out, ActionP2Down)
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

// Tick emits DAS/ARR repeats (Left/Right/Down, P2 Up/Down) and UP_HOLD repeats.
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
		// Distinct UP_HOLD keeps Pong P1 gliding upward and Snake alive without
		// re-triggering Tetris hard drop, Cave Flyer flap, or 2048 slide.
		out = append(out, ActionUpHold)
		m.holdU.nextDue = now.Add(arrUpHold)
	}
	if m.holdP2U.held && !now.Before(m.holdP2U.nextDue) {
		out = append(out, ActionP2Up)
		m.holdP2U.nextDue = now.Add(arrP2)
	}
	if m.holdP2D.held && !now.Before(m.holdP2D.nextDue) {
		out = append(out, ActionP2Down)
		m.holdP2D.nextDue = now.Add(arrP2)
	}
	return out
}

func (m *Mapper) AnyHeld() bool {
	return m.holdL.held || m.holdR.held || m.holdU.held || m.holdD.held || m.holdP2U.held || m.holdP2D.held
}
