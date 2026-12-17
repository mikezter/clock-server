#pragma once

#include <cstdint>

#include <lwip/ip_addr.h>
#include <lwip/udp.h>

#include "esphome/components/snake/snake.h"
#include "esphome/components/tetris/tetris.h"
#include "esphome/components/worker_sync/worker_sync.h"
#include "esphome/core/component.h"

namespace esphome {
namespace game_input {

// 6-byte UDP wire protocol (little-endian):
//   [0..1] Magic: 'O', 'G' (0x4F, 0x47)
//   [2]    Version: 1
//   [3]    Action code (Action enum below)
//   [4..5] uint16_t sequence number (deduplicated for 2x WiFi retransmit)
enum class Action : uint8_t {
  LEFT = 0x01,
  RIGHT = 0x02,
  UP = 0x03,
  DOWN = 0x04,
  ROTATE_CW = 0x05,
  ROTATE_CCW = 0x06,
  HARD_DROP = 0x07,
  RESTART = 0x08,
  KEEPALIVE = 0x09,
  SELECT_TETRIS = 0x10,
  SELECT_SNAKE = 0x11,
  SELECT_CLOCK = 0x12,
};

// Non-blocking lwIP raw UDP receiver for playable Tetris & Snake.
// Callback only copies 6 bytes into a fixed ring buffer and frees the pbuf;
// loop() deduplicates and dispatches on the main thread.
class GameInput : public Component {
 public:
  void set_port(uint16_t port) { this->port_ = port; }
  void set_tetris(tetris::Tetris *tetris) { this->tetris_ = tetris; }
  void set_snake(snake::SnakeGame *snake) { this->snake_ = snake; }
  void set_worker(worker_sync::WorkerSync *worker) { this->worker_ = worker; }

  void setup() override {}
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::AFTER_WIFI; }

  // Cancel manual play on both games (e.g. when physical panel button dismisses).
  void exit_manual();

 protected:
  static constexpr uint8_t MAGIC0 = 'O';
  static constexpr uint8_t MAGIC1 = 'G';
  static constexpr uint8_t PROTOCOL_VERSION = 1;
  static constexpr size_t PACKET_LEN = 6;
  static constexpr int TETRIS_IMAGE_ID = 9;
  static constexpr int SNAKE_IMAGE_ID = 10;

  static constexpr uint8_t QUEUE_SIZE = 16;
  static constexpr uint8_t QUEUE_MASK = QUEUE_SIZE - 1;
  static constexpr uint8_t DEDUP_SLOTS = 4;
  static constexpr uint32_t DEDUP_WINDOW_MS = 250;

  struct Event {
    uint8_t action;
    uint16_t seq;
  };

  struct SeenSeq {
    uint16_t seq;
    uint32_t ms;
    bool valid;
  };

  void bind_();
  bool is_duplicate_(uint16_t seq, uint32_t now);
  void dispatch_(Action action);
  static void s_recv_(void *arg, struct udp_pcb *pcb, struct pbuf *p, const ip_addr_t *addr, u16_t port);

  uint16_t port_{4210};
  tetris::Tetris *tetris_{nullptr};
  snake::SnakeGame *snake_{nullptr};
  worker_sync::WorkerSync *worker_{nullptr};

  struct udp_pcb *pcb_{nullptr};
  bool bound_{false};
  uint32_t next_bind_retry_{0};

  // Single-producer (lwIP callback) / single-consumer (loop()) ring buffer.
  Event queue_[QUEUE_SIZE]{};
  volatile uint8_t head_{0};
  volatile uint8_t tail_{0};

  SeenSeq seen_[DEDUP_SLOTS]{};
  uint8_t seen_pos_{0};
};

}  // namespace game_input
}  // namespace esphome
