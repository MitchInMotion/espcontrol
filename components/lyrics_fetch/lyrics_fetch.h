#pragma once

#include "esphome/components/http_request/http_request.h"
#include "esphome/core/component.h"
#include "esphome/core/helpers.h"

#include <string>

namespace esphome {
namespace lyrics_fetch {

/**
 * @brief Fetch time-synced lyrics for the current track from LRCLIB (lrclib.net).
 *
 * Track requests are debounced so rapid skips and out-of-order metadata updates
 * settle into a single HTTP GET. Responses are parsed from JSON + LRC into a
 * size-capped line table.
 *
 * All bulk data lives in PSRAM-preferred allocations (download buffer, lyric
 * text arena, line entry table) so the component stays viable on devices with
 * very little free internal RAM. A configurable internal-heap gate skips the
 * fetch entirely when the device is momentarily too tight to open a TLS
 * connection safely.
 */
class LyricsFetch : public Component, public Parented<esphome::http_request::HttpRequestComponent> {
 public:
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::LATE; }

  void set_base_url(const std::string &base_url) { this->base_url_ = base_url; }
  void set_user_agent(const std::string &user_agent) { this->user_agent_ = user_agent; }
  void set_max_lines(int max_lines) { this->max_lines_ = max_lines < 1 ? 1 : (size_t) max_lines; }
  void set_max_response_bytes(int max_bytes) {
    this->max_response_bytes_ = max_bytes < 1024 ? 1024 : (size_t) max_bytes;
  }
  void set_debounce_ms(int debounce_ms) { this->debounce_ms_ = debounce_ms < 0 ? 0 : (uint32_t) debounce_ms; }
  void set_min_internal_heap(int min_bytes) {
    this->min_internal_heap_ = min_bytes < 0 ? 0 : (size_t) min_bytes;
  }

  /**
   * Request lyrics for a track. Returns true when the lyric state changed (a
   * new lookup was armed or the current data was cleared). A repeat call for
   * the current track returns false and only refreshes the album/duration of
   * a lookup still waiting in debounce, so late-arriving metadata improves the
   * match without triggering a second fetch.
   */
  bool request_track(const std::string &artist, const std::string &title, const std::string &album, int duration_s);

  /** Drop all lyric data and cancel any in-flight request. */
  void clear();

  /** A lookup finished and produced usable lyric lines or an instrumental flag. */
  bool ready() const { return this->state_ == State::READY; }
  bool has_synced() const { return this->state_ == State::READY && this->entry_count_ > 0; }
  bool is_instrumental() const { return this->state_ == State::READY && this->instrumental_; }
  size_t line_count() const { return this->entry_count_; }

  /** Text of line at index; empty string when out of range. Valid until the next track change. */
  const char *line_text(int index) const;

  /** Index of the line active at the given playback position, or -1 before the first line. */
  int line_index_for(float position_s) const;

  template<typename F> void add_on_result_callback(F &&callback) {
    std::function<void(bool)> cb(std::forward<F>(callback));
    if (cb) this->result_callback_.add(std::move(cb));
  }

 protected:
  enum class State {
    IDLE,
    DEBOUNCE,
    READ,
    RETRY_WAIT,
    READY,
    EMPTY,
  };

  struct LyricEntry {
    uint32_t time_ms;
    uint32_t text_offset;
  };

  void begin_fetch_();
  void finish_with_result_(bool found);
  void fail_transient_();
  void end_connection_();
  void release_body_();
  void release_lines_();
  bool internal_heap_ok_() const;
  bool parse_response_();
  void parse_lrc_(const char *synced);
  std::string build_url_() const;

  CallbackManager<void(bool)> result_callback_{};
  std::shared_ptr<http_request::HttpContainer> downloader_{nullptr};

  std::string base_url_{"https://lrclib.net/api/get"};
  std::string user_agent_{"EspControl"};
  size_t max_lines_{250};
  size_t max_response_bytes_{32768};
  uint32_t debounce_ms_{1500};
  size_t min_internal_heap_{20480};

  State state_{State::IDLE};
  std::string track_key_{};
  std::string artist_{};
  std::string title_{};
  std::string album_{};
  int duration_s_{0};
  bool instrumental_{false};
  bool skip_album_{false};  // set after a 404 to retry the lookup without the album filter

  // PSRAM-preferred storage: raw response, then lyric text + line table.
  RAMAllocator<uint8_t> body_allocator_{};
  RAMAllocator<char> text_allocator_{};
  RAMAllocator<LyricEntry> entry_allocator_{};
  uint8_t *body_{nullptr};
  size_t body_capacity_{0};
  size_t body_used_{0};
  char *text_arena_{nullptr};
  size_t text_arena_capacity_{0};
  size_t text_arena_used_{0};
  LyricEntry *entries_{nullptr};
  size_t entry_count_{0};

  uint32_t deadline_ms_{0};
  uint32_t last_data_ms_{0};
  int retry_count_{0};
  int heap_wait_count_{0};

  static constexpr uint32_t RETRY_DELAY_MS = 10000;
  static constexpr uint32_t HEAP_WAIT_DELAY_MS = 5000;
  static constexpr uint32_t READ_STALL_TIMEOUT_MS = 10000;
  static constexpr size_t MAX_TOTAL_TEXT_BYTES = 16384;
  static constexpr size_t MIN_INTERNAL_LARGEST_BLOCK = 4096;
  static constexpr int MAX_RETRIES = 1;
  static constexpr int MAX_HEAP_WAITS = 3;
};

}  // namespace lyrics_fetch
}  // namespace esphome
