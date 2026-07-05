#pragma once

#include "esphome/components/http_request/http_request.h"
#include "esphome/core/component.h"
#include "esphome/core/helpers.h"

#include <string>
#include <vector>

namespace esphome {
namespace lyrics_fetch {

struct LyricLine {
  uint32_t time_ms;
  std::string text;
};

/**
 * @brief Fetch time-synced lyrics for the current track from LRCLIB (lrclib.net).
 *
 * Track requests are debounced so rapid skips and out-of-order metadata updates
 * settle into a single HTTP GET. Responses are parsed from JSON + LRC into a
 * size-capped line table that can be queried by playback position.
 */
class LyricsFetch : public Component, public Parented<esphome::http_request::HttpRequestComponent> {
 public:
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::LATE; }

  void set_user_agent(const std::string &user_agent) { this->user_agent_ = user_agent; }
  void set_max_lines(int max_lines) { this->max_lines_ = max_lines < 1 ? 1 : (size_t) max_lines; }
  void set_max_response_bytes(int max_bytes) {
    this->max_response_bytes_ = max_bytes < 1024 ? 1024 : (size_t) max_bytes;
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
  bool has_synced() const { return this->state_ == State::READY && !this->lines_.empty(); }
  bool is_instrumental() const { return this->state_ == State::READY && this->instrumental_; }
  size_t line_count() const { return this->lines_.size(); }

  /** Text of line at index; empty string when out of range. */
  const std::string &line_text(int index) const;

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

  void begin_fetch_();
  void finish_with_result_(bool found);
  void fail_transient_();
  void end_connection_();
  void release_body_();
  bool parse_response_();
  void parse_lrc_(const char *synced);
  std::string build_url_() const;

  CallbackManager<void(bool)> result_callback_{};
  std::shared_ptr<http_request::HttpContainer> downloader_{nullptr};

  std::string user_agent_{"EspControl"};
  size_t max_lines_{250};
  size_t max_response_bytes_{32768};

  State state_{State::IDLE};
  std::string track_key_{};
  std::string artist_{};
  std::string title_{};
  std::string album_{};
  int duration_s_{0};
  bool instrumental_{false};
  std::vector<LyricLine> lines_{};
  std::string body_{};
  uint32_t deadline_ms_{0};
  uint32_t last_data_ms_{0};
  int retry_count_{0};

  static constexpr uint32_t DEBOUNCE_MS = 1500;
  static constexpr uint32_t RETRY_DELAY_MS = 10000;
  static constexpr uint32_t READ_STALL_TIMEOUT_MS = 10000;
  static constexpr size_t MAX_TOTAL_TEXT_BYTES = 8192;
  static constexpr int MAX_RETRIES = 1;
};

}  // namespace lyrics_fetch
}  // namespace esphome
