// panel-gamepad: bridges a Bluetooth DualShock 4 controller on this PC to the
// IKEA OBEGRÄNSAD 16x16 LED panel over low-latency LAN UDP (port 4210).
//
// Global buttons (active anytime):
//   L1          -> switch panel to Tetris (instant UDP + async Worker POST /set)
//   R1          -> switch panel to Snake  (instant UDP + async Worker POST /set)
//   L2          -> cycle previous game across all 7 playable games
//   R2 / Share  -> cycle next game across all 7 playable games
//   PS          -> back to Clock          (instant UDP -> worker.dismiss())
//
// Gameplay (routed to whichever game is active; 5 s idle returns control to AI):
//   D-pad / Left Stick -> move / steer (DAS/ARR auto-repeat)
//   Right Stick U/D    -> Player 2 paddle in 2P Pong
//   Cross / Triangle   -> rotate CW / CCW (Tetris) / launch / flap / fire
//   Square / Up        -> hard drop (Tetris) / steer / flap / fire
//   Options            -> restart game
package main

import (
	"bytes"
	"context"
	"encoding/json"
	"flag"
	"fmt"
	"io"
	"log"
	"net"
	"net/http"
	"os"
	"os/signal"
	"sync"
	"syscall"
	"time"
)

var (
	hostFlag   = flag.String("host", envOr("PANEL_HOST", "obegraensad-clock.local"), "panel hostname or IP")
	portFlag   = flag.Int("port", 4210, "panel UDP game_input port")
	workerFlag = flag.String("worker", envOr("PANEL_WORKER", "https://clock-server.mikezter.workers.dev"), "Cloudflare Worker base URL (empty to disable)")
	devFlag    = flag.String("device", "", "evdev path override, e.g. /dev/input/event8 (default: auto-detect DS4)")
	verbose    = flag.Bool("v", false, "log every sent action")
	token      = os.Getenv("PANEL_TOKEN")
)

func envOr(key, fallback string) string {
	if v := os.Getenv(key); v != "" {
		return v
	}
	return fallback
}

type udpSender struct {
	target string
	mu     sync.Mutex
	conn   *net.UDPConn
	addr   *net.UDPAddr
	lastIP time.Time
	seq    uint16
}

func newUDPSender(host string, port int) *udpSender {
	return &udpSender{target: fmt.Sprintf("%s:%d", host, port)}
}

func (s *udpSender) ensureAddrLocked(force bool) (*net.UDPConn, *net.UDPAddr, error) {
	if s.conn == nil {
		c, err := net.ListenUDP("udp4", nil)
		if err != nil {
			return nil, nil, err
		}
		s.conn = c
	}
	if force || s.addr == nil || time.Since(s.lastIP) > 5*time.Minute {
		a, err := net.ResolveUDPAddr("udp4", s.target)
		if err != nil {
			return s.conn, s.addr, err
		}
		if s.addr == nil || s.addr.String() != a.String() {
			log.Printf("panel target resolved: %s -> %s", s.target, a)
		}
		s.addr = a
		s.lastIP = time.Now()
	}
	return s.conn, s.addr, nil
}

func (s *udpSender) Send(action Action) {
	s.mu.Lock()
	s.seq++
	seq := s.seq
	pkt := EncodePacket(action, seq)
	conn, addr, err := s.ensureAddrLocked(false)
	s.mu.Unlock()

	if err != nil && addr == nil {
		log.Printf("resolve %s: %v", s.target, err)
		return
	}
	if _, err := conn.WriteToUDP(pkt[:], addr); err != nil {
		// Force re-resolve next time in case DHCP IP changed.
		s.mu.Lock()
		_, newAddr, rerr := s.ensureAddrLocked(true)
		s.mu.Unlock()
		if rerr == nil && newAddr != nil {
			_, _ = conn.WriteToUDP(pkt[:], newAddr)
			addr = newAddr
		}
	}
	if *verbose {
		log.Printf("tx %s (seq=%d)", action, seq)
	}

	// Redundant re-send after 10 ms (same seq, deduplicated on ESP8266) for WiFi reliability.
	if action != ActionKeepalive && action != ActionUpHold {
		go func(b [packetSize]byte, a *net.UDPAddr) {
			time.Sleep(10 * time.Millisecond)
			s.mu.Lock()
			c := s.conn
			s.mu.Unlock()
			if c != nil && a != nil {
				_, _ = c.WriteToUDP(b[:], a)
			}
		}(pkt, addr)
	}
}

func (s *udpSender) Close() {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.conn != nil {
		_ = s.conn.Close()
		s.conn = nil
	}
}

var workerClient = &http.Client{Timeout: 3 * time.Second}

func syncWorkerImage(img int) {
	if *workerFlag == "" {
		return
	}
	go func() {
		body, _ := json.Marshal(struct {
			Img int `json:"img"`
			TTL int `json:"ttl"`
		}{Img: img, TTL: 0})
		req, err := http.NewRequest(http.MethodPost, *workerFlag+"/set", bytes.NewReader(body))
		if err != nil {
			return
		}
		req.Header.Set("Content-Type", "application/json")
		if token != "" {
			req.Header.Set("X-Token", token)
		}
		resp, err := workerClient.Do(req)
		if err != nil {
			log.Printf("worker /set img=%d failed: %v", img, err)
			return
		}
		_, _ = io.Copy(io.Discard, resp.Body)
		_ = resp.Body.Close()
		if resp.StatusCode >= 300 {
			log.Printf("worker /set img=%d: HTTP %d", img, resp.StatusCode)
		}
	}()
}

func dispatchAction(sender *udpSender, a Action) {
	sender.Send(a)
	if g, ok := gameForSelectAction(a); ok {
		log.Printf("select -> %s (img %d)", g.name, g.img)
		syncWorkerImage(g.img)
		return
	}
	if a == ActionSelectClock {
		log.Printf("PS -> Clock")
	}
}

func runDevice(ctx context.Context, path, name string, sender *udpSender) error {
	f, err := os.Open(path)
	if err != nil {
		return err
	}
	defer f.Close()

	rx, _ := ioctlGetAbsInfo(f.Fd(), absX)
	ry, _ := ioctlGetAbsInfo(f.Fd(), absY)
	rry, _ := ioctlGetAbsInfo(f.Fd(), absRY)
	log.Printf("connected: %s (%s) absX=[%d..%d] absY=[%d..%d] absRY=[%d..%d]",
		name, path, rx.Min, rx.Max, ry.Min, ry.Max, rry.Min, rry.Max)

	mapper := NewMapper(rx, ry, rry)
	events := make(chan inputEvent, 64)
	errCh := make(chan error, 1)

	go func() {
		for {
			ev, err := readInputEvent(f)
			if err != nil {
				errCh <- err
				return
			}
			select {
			case events <- ev:
			case <-ctx.Done():
				return
			}
		}
	}()

	// Close fd on shutdown so blocking read exits cleanly.
	stopClose := make(chan struct{})
	defer close(stopClose)
	go func() {
		select {
		case <-ctx.Done():
			_ = f.Close()
		case <-stopClose:
		}
	}()

	ticker := time.NewTicker(10 * time.Millisecond)
	defer ticker.Stop()

	for {
		select {
		case <-ctx.Done():
			return nil
		case err := <-errCh:
			return err
		case ev := <-events:
			now := time.Now()
			for _, a := range mapper.HandleEvent(ev.Type, ev.Code, ev.Value, now) {
				dispatchAction(sender, a)
			}
		case now := <-ticker.C:
			if !mapper.AnyHeld() {
				continue
			}
			for _, a := range mapper.Tick(now) {
				dispatchAction(sender, a)
			}
		}
	}
}

func main() {
	flag.Parse()
	log.SetFlags(log.Ltime)

	ctx, stop := signal.NotifyContext(context.Background(), syscall.SIGINT, syscall.SIGTERM)
	defer stop()

	sender := newUDPSender(*hostFlag, *portFlag)
	defer sender.Close()

	log.Printf("panel-gamepad starting (target=%s:%d worker=%s)", *hostFlag, *portFlag, *workerFlag)

	waitingLogged := false
	for ctx.Err() == nil {
		path, name, err := findDS4(*devFlag)
		if err != nil {
			if !waitingLogged {
				log.Printf("waiting for DualShock 4 (%v)...", err)
				waitingLogged = true
			}
			select {
			case <-ctx.Done():
				return
			case <-time.After(time.Second):
			}
			continue
		}
		waitingLogged = false
		if err := runDevice(ctx, path, name, sender); err != nil && ctx.Err() == nil {
			log.Printf("controller disconnected (%s): %v", path, err)
			select {
			case <-ctx.Done():
				return
			case <-time.After(time.Second):
			}
		}
	}
}
