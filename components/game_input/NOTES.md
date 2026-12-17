# game_input: notes for changes here

Non-blocking LAN UDP controller receiver for all 7 playable games (`obegraensad-clock.yaml` only; not included in `common.yaml`). Entry point: `../../AGENTS.md`.

## Invariants

- Uses lwIP raw UDP (`lwip/udp.h`: `udp_new`, `udp_bind`, `udp_recv`) bound lazily in `loop()` once WiFi is connected.
- `s_recv_()` runs in lwIP context: it MUST only copy 6 bytes via `pbuf_copy_partial()` into the fixed 16-slot ring buffer and call `pbuf_free(p)` immediately. Zero heap allocations, zero blocking, zero logging in the callback.
- `loop()` drains the ring buffer, deduplicates redundant 2× packets sent by `gamepad/panel-gamepad` via a 4-slot 250 ms `(seq, ms)` window, and routes events to the active game (`9` Tetris, `10` Snake, `18` Breakout, `19` Pong, `20` Cave Flyer, `21` Space Invaders, `22` 2048) or `worker_sync`.
- While any game `is_manual()` (within 5 s of controller input), `worker_sync::set_hold_active(true)` prevents a Worker TTL expiry (`0`) from kicking the player back to the clock mid-game. Explicit `dismiss()` (PS button or physical button) always clears manual mode immediately.

## Wire format (UDP port 4210, 6 bytes LE)

- `[0..1]` Magic `'O'`, `'G'` (`0x4F, 0x47`)
- `[2]` Version `1`
- `[3]` Action:
  - Gameplay: `0x01` LEFT, `0x02` RIGHT, `0x03` UP, `0x04` DOWN, `0x05` ROTATE_CW (also primary Action/Flap/Fire), `0x06` ROTATE_CCW, `0x07` HARD_DROP, `0x08` RESTART, `0x09` KEEPALIVE, `0x0A` P2_UP (Right Stick Up for 2P Pong), `0x0B` P2_DOWN (Right Stick Down for 2P Pong), `0x0C` UP_HOLD (held-Up repeat for Pong P1 without re-firing Tetris hard drop)
  - Game selection: `0x10` SELECT_TETRIS (`9`), `0x11` SELECT_SNAKE (`10`), `0x12` SELECT_CLOCK (`0`), `0x13` SELECT_BREAKOUT (`18`), `0x14` SELECT_PONG (`19`), `0x15` SELECT_CAVE_FLYER (`20`), `0x16` SELECT_INVADERS (`21`), `0x17` SELECT_2048 (`22`)
- `[4..5]` `uint16_t` sequence number (keep in sync with `gamepad/protocol.go`)
