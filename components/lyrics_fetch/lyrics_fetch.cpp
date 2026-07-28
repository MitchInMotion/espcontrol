#include "lyrics_fetch.h"

#include <algorithm>
#include <cctype>
#include <cinttypes>
#include <cstring>

#include "esphome/components/json/json_util.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#ifdef USE_ESP32
#include "esp_heap_caps.h"
#endif

namespace esphome {
namespace lyrics_fetch {

static const char *const TAG = "lyrics_fetch";

static const int HTTP_CODE_OK = 200;
static const int HTTP_CODE_NOT_FOUND = 404;

static std::string url_encode(const std::string &value) {
  static const char *hex = "0123456789ABCDEF";
  std::string out;
  out.reserve(value.size() * 3 / 2);
  for (unsigned char c : value) {
    bool unreserved = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' ||
                      c == '.' || c == '_' || c == '~';
    if (unreserved) {
      out.push_back((char) c);
    } else {
      out.push_back('%');
      out.push_back(hex[c >> 4]);
      out.push_back(hex[c & 0x0F]);
    }
  }
  return out;
}

// Parse an LRC time tag body such as "01:23.45", "01:23.456" or "01:23".
static bool parse_lrc_timestamp(const char *tag, size_t len, uint32_t &out_ms) {
  size_t colon = 0;
  while (colon < len && tag[colon] != ':') colon++;
  if (colon == len || colon == 0) return false;
  for (size_t i = 0; i < colon; i++) {
    if (!isdigit((unsigned char) tag[i])) return false;
  }
  uint32_t minutes = 0;
  for (size_t i = 0; i < colon; i++) minutes = minutes * 10 + (tag[i] - '0');

  size_t pos = colon + 1;
  uint32_t seconds = 0;
  size_t sec_digits = 0;
  while (pos < len && isdigit((unsigned char) tag[pos])) {
    seconds = seconds * 10 + (tag[pos] - '0');
    pos++;
    sec_digits++;
  }
  if (sec_digits == 0 || sec_digits > 2 || seconds >= 60) return false;

  uint32_t fraction_ms = 0;
  if (pos < len) {
    if (tag[pos] != '.' && tag[pos] != ':') return false;
    pos++;
    uint32_t scale = 100;
    size_t frac_digits = 0;
    while (pos < len && isdigit((unsigned char) tag[pos]) && frac_digits < 3) {
      fraction_ms += (tag[pos] - '0') * scale;
      scale /= 10;
      pos++;
      frac_digits++;
    }
    while (pos < len && isdigit((unsigned char) tag[pos])) pos++;
    if (frac_digits == 0 || pos != len) return false;
  }

  out_ms = (minutes * 60 + seconds) * 1000 + fraction_ms;
  return true;
}

void LyricsFetch::dump_config() {
  ESP_LOGCONFIG(TAG, "Lyrics Fetch (LRCLIB):");
  ESP_LOGCONFIG(TAG, "  Max lines: %zu", this->max_lines_);
  ESP_LOGCONFIG(TAG, "  Max response bytes: %zu", this->max_response_bytes_);
  ESP_LOGCONFIG(TAG, "  Debounce: %" PRIu32 "ms", this->debounce_ms_);
  ESP_LOGCONFIG(TAG, "  Min internal heap: %zu", this->min_internal_heap_);
}

bool LyricsFetch::internal_heap_ok_() const {
#ifdef USE_ESP32
  if (this->min_internal_heap_ == 0) return true;
  size_t internal_free = heap_caps_get_free_size(MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
  size_t internal_largest = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
  if (internal_free < this->min_internal_heap_ || internal_largest < MIN_INTERNAL_LARGEST_BLOCK) {
    ESP_LOGD(TAG, "Internal heap tight (free=%zu largest=%zu); postponing lyrics fetch", internal_free,
             internal_largest);
    return false;
  }
#endif
  return true;
}

bool LyricsFetch::request_track(const std::string &artist, const std::string &title, const std::string &album,
                                int duration_s) {
  if (artist.empty() || title.empty()) {
    bool had_data = !this->track_key_.empty();
    this->clear();
    return had_data;
  }
  std::string key = artist + "\x1f" + title;
  if (key == this->track_key_) {
    if (this->state_ == State::DEBOUNCE) {
      if (!album.empty()) this->album_ = album;
      if (duration_s > 0) this->duration_s_ = duration_s;
    }
    return false;
  }

  this->end_connection_();
  this->release_body_();
  this->release_lines_();
  this->instrumental_ = false;
  this->retry_count_ = 0;
  this->heap_wait_count_ = 0;
  this->skip_album_ = false;
  this->track_key_ = key;
  this->artist_ = artist;
  this->title_ = title;
  this->album_ = album;
  this->duration_s_ = duration_s;
  this->state_ = State::DEBOUNCE;
  this->deadline_ms_ = millis() + this->debounce_ms_;
  this->enable_loop();
  ESP_LOGD(TAG, "Track changed; lyrics lookup armed");
  return true;
}

void LyricsFetch::clear() {
  this->end_connection_();
  this->release_body_();
  this->release_lines_();
  this->instrumental_ = false;
  this->retry_count_ = 0;
  this->heap_wait_count_ = 0;
  this->track_key_.clear();
  this->artist_.clear();
  this->title_.clear();
  this->album_.clear();
  this->duration_s_ = 0;
  this->skip_album_ = false;
  this->state_ = State::IDLE;
}

const char *LyricsFetch::line_text(int index) const {
  if (index < 0 || (size_t) index >= this->entry_count_ || this->text_arena_ == nullptr) return "";
  return this->text_arena_ + this->entries_[(size_t) index].text_offset;
}

int LyricsFetch::line_index_for(float position_s) const {
  if (this->entry_count_ == 0 || position_s < 0.0f) return -1;
  uint32_t position_ms = (uint32_t) (position_s * 1000.0f);
  int low = 0;
  int high = (int) this->entry_count_ - 1;
  int result = -1;
  while (low <= high) {
    int mid = (low + high) / 2;
    if (this->entries_[(size_t) mid].time_ms <= position_ms) {
      result = mid;
      low = mid + 1;
    } else {
      high = mid - 1;
    }
  }
  return result;
}

std::string LyricsFetch::build_url_() const {
  std::string url = this->base_url_;
  url += "?artist_name=" + url_encode(this->artist_);
  url += "&track_name=" + url_encode(this->title_);
  if (!this->skip_album_ && !this->album_.empty()) {
    url += "&album_name=" + url_encode(this->album_);
  }
  if (this->duration_s_ > 0) {
    url += "&duration=" + std::to_string(this->duration_s_);
  }
  return url;
}

void LyricsFetch::begin_fetch_() {
  std::vector<http_request::Header> headers = {};
  headers.push_back(http_request::Header{"Accept", "application/json"});
  headers.push_back(http_request::Header{"User-Agent", this->user_agent_});

  std::string url = this->build_url_();
  ESP_LOGD(TAG, "Requesting lyrics for '%s' by '%s'", this->title_.c_str(), this->artist_.c_str());
  this->downloader_ = this->parent_->get(url, headers);

  if (this->downloader_ == nullptr) {
    ESP_LOGW(TAG, "Lyrics request failed before response");
    this->fail_transient_();
    return;
  }

  int http_code = this->downloader_->status_code;
  if (http_code == HTTP_CODE_NOT_FOUND) {
    this->end_connection_();
    // LRCLIB /api/get is an exact match on artist+title+album+duration. Spotify
    // often reports a playlist/compilation album name (e.g. "Discover Meat Loaf")
    // that does not match the real album, causing a spurious miss. Retry once
    // without the album; the duration match still guards against picking a
    // different-length version of the track.
    if (!this->skip_album_ && !this->album_.empty()) {
      ESP_LOGD(TAG, "No exact match (HTTP 404); retrying without album name");
      this->skip_album_ = true;
      this->deadline_ms_ = millis();
      this->state_ = State::RETRY_WAIT;
      return;
    }
    ESP_LOGD(TAG, "No lyrics found for this track (HTTP 404)");
    this->finish_with_result_(false);
    return;
  }
  if (http_code != HTTP_CODE_OK) {
    ESP_LOGW(TAG, "Lyrics request failed: HTTP %d", http_code);
    this->end_connection_();
    this->fail_transient_();
    return;
  }

  size_t content_length = this->downloader_->content_length;
  if (content_length > this->max_response_bytes_) {
    ESP_LOGW(TAG, "Lyrics response too large: %zu bytes", content_length);
    this->end_connection_();
    this->finish_with_result_(false);
    return;
  }

  size_t capacity = content_length > 0 ? content_length : this->max_response_bytes_;
  this->body_ = this->body_allocator_.allocate(capacity);
  if (this->body_ == nullptr) {
    ESP_LOGW(TAG, "Could not allocate %zu byte lyrics download buffer", capacity);
    this->end_connection_();
    this->finish_with_result_(false);
    return;
  }
  this->body_capacity_ = capacity;
  this->body_used_ = 0;
  this->state_ = State::READ;
  this->last_data_ms_ = millis();
}

void LyricsFetch::loop() {
  switch (this->state_) {
    case State::IDLE:
    case State::READY:
    case State::EMPTY:
      this->disable_loop();
      return;

    case State::DEBOUNCE:
      if ((int32_t) (millis() - this->deadline_ms_) < 0) return;
      if (!this->internal_heap_ok_()) {
        if (this->heap_wait_count_ >= MAX_HEAP_WAITS) {
          ESP_LOGW(TAG, "Skipping lyrics for this track: internal heap stayed low");
          this->finish_with_result_(false);
          return;
        }
        this->heap_wait_count_++;
        this->deadline_ms_ = millis() + HEAP_WAIT_DELAY_MS;
        return;
      }
      this->begin_fetch_();
      return;

    case State::RETRY_WAIT:
      if ((int32_t) (millis() - this->deadline_ms_) < 0) return;
      if (!this->internal_heap_ok_()) {
        this->deadline_ms_ = millis() + HEAP_WAIT_DELAY_MS;
        return;
      }
      this->begin_fetch_();
      return;

    case State::READ: {
      if (this->downloader_ == nullptr || this->body_ == nullptr) {
        this->fail_transient_();
        return;
      }
      if (this->body_used_ >= this->body_capacity_ && !this->downloader_->is_read_complete()) {
        if (this->body_capacity_ >= this->max_response_bytes_) {
          ESP_LOGW(TAG, "Lyrics response exceeded %zu bytes; aborting", this->max_response_bytes_);
          this->end_connection_();
          this->finish_with_result_(false);
          return;
        }
        // Content-Length lied low; grow up to the cap.
        size_t next_capacity = std::min(this->max_response_bytes_, this->body_capacity_ * 2);
        uint8_t *grown = this->body_allocator_.reallocate(this->body_, next_capacity);
        if (grown == nullptr) {
          ESP_LOGW(TAG, "Could not grow lyrics download buffer");
          this->end_connection_();
          this->finish_with_result_(false);
          return;
        }
        this->body_ = grown;
        this->body_capacity_ = next_capacity;
      }
      size_t available = this->body_capacity_ - this->body_used_;
      if (available > 0) {
        int len = this->downloader_->read(this->body_ + this->body_used_, std::min<size_t>(available, 1024));
        if (len > 0) {
          this->body_used_ += (size_t) len;
          this->last_data_ms_ = millis();
          return;
        }
        if (len < 0) {
          ESP_LOGW(TAG, "Lyrics download failed while reading: %d", len);
          this->end_connection_();
          this->fail_transient_();
          return;
        }
      }
      if (this->downloader_->is_read_complete()) {
        this->end_connection_();
        bool found = this->parse_response_();
        this->finish_with_result_(found);
        return;
      }
      if (millis() - this->last_data_ms_ > READ_STALL_TIMEOUT_MS) {
        ESP_LOGW(TAG, "Lyrics download stalled (buffered %zu bytes)", this->body_used_);
        this->end_connection_();
        this->fail_transient_();
        return;
      }
      return;
    }
  }
}

bool LyricsFetch::parse_response_() {
  if (this->body_ == nullptr || this->body_used_ == 0) {
    return false;
  }
  bool parsed = json::parse_json(this->body_, this->body_used_, [this](JsonObject root) -> bool {
    this->instrumental_ = root["instrumental"] | false;
    const char *synced = root["syncedLyrics"];
    if (synced != nullptr && synced[0] != '\0') {
      this->parse_lrc_(synced);
    }
    return true;
  });
  this->release_body_();
  if (!parsed) {
    ESP_LOGW(TAG, "Could not parse lyrics response");
    this->release_lines_();
    return false;
  }
  if (this->entry_count_ > 0) {
    std::stable_sort(this->entries_, this->entries_ + this->entry_count_,
                     [](const LyricEntry &a, const LyricEntry &b) { return a.time_ms < b.time_ms; });
    ESP_LOGI(TAG, "Loaded %zu synced lyric lines (%zu bytes of text)", this->entry_count_, this->text_arena_used_);
    return true;
  }
  if (this->instrumental_) {
    ESP_LOGI(TAG, "Track is instrumental");
    return true;
  }
  ESP_LOGD(TAG, "Response has no synced lyrics");
  return false;
}

void LyricsFetch::parse_lrc_(const char *synced) {
  this->release_lines_();
  size_t synced_len = strlen(synced);

  // One PSRAM arena for all line text plus a flat entry table; nothing here
  // touches the internal heap after these two allocations.
  size_t text_capacity = std::min(synced_len + 1, MAX_TOTAL_TEXT_BYTES + this->max_lines_);
  this->text_arena_ = this->text_allocator_.allocate(text_capacity);
  this->entries_ = this->entry_allocator_.allocate(this->max_lines_);
  if (this->text_arena_ == nullptr || this->entries_ == nullptr) {
    ESP_LOGW(TAG, "Could not allocate lyric line storage");
    this->release_lines_();
    return;
  }
  this->text_arena_capacity_ = text_capacity;
  this->text_arena_used_ = 0;
  this->entry_count_ = 0;

  size_t total_text_bytes = 0;
  size_t line_start = 0;
  while (line_start <= synced_len && this->entry_count_ < this->max_lines_) {
    const char *line = synced + line_start;
    const char *newline = (const char *) memchr(line, '\n', synced_len - line_start);
    size_t line_len = newline != nullptr ? (size_t) (newline - line) : synced_len - line_start;
    line_start += line_len + 1;

    // Collect the leading time tags; lines without one (LRC metadata such as
    // [ar:...] or stray text) are skipped entirely.
    uint32_t stamps[8];
    size_t stamp_count = 0;
    size_t pos = 0;
    while (pos < line_len && line[pos] == '[') {
      const char *close = (const char *) memchr(line + pos, ']', line_len - pos);
      if (close == nullptr) break;
      uint32_t stamp_ms;
      if (!parse_lrc_timestamp(line + pos + 1, (size_t) (close - (line + pos + 1)), stamp_ms)) break;
      if (stamp_count < sizeof(stamps) / sizeof(stamps[0])) {
        stamps[stamp_count++] = stamp_ms;
      }
      pos = (size_t) (close - line) + 1;
    }
    if (stamp_count == 0) continue;

    // Trim the text after the tags.
    size_t text_begin = pos;
    size_t text_end = line_len;
    while (text_begin < text_end &&
           (line[text_begin] == ' ' || line[text_begin] == '\t' || line[text_begin] == '\r')) {
      text_begin++;
    }
    while (text_end > text_begin &&
           (line[text_end - 1] == ' ' || line[text_end - 1] == '\t' || line[text_end - 1] == '\r')) {
      text_end--;
    }
    size_t content_len = text_end - text_begin;
    if (total_text_bytes + content_len > MAX_TOTAL_TEXT_BYTES ||
        this->text_arena_used_ + content_len + 1 > this->text_arena_capacity_) {
      ESP_LOGW(TAG, "Lyrics text cap reached; truncating at %zu lines", this->entry_count_);
      return;
    }
    total_text_bytes += content_len;

    uint32_t offset = (uint32_t) this->text_arena_used_;
    memcpy(this->text_arena_ + this->text_arena_used_, line + text_begin, content_len);
    this->text_arena_[this->text_arena_used_ + content_len] = '\0';
    this->text_arena_used_ += content_len + 1;

    for (size_t i = 0; i < stamp_count; i++) {
      if (this->entry_count_ >= this->max_lines_) return;
      this->entries_[this->entry_count_++] = LyricEntry{stamps[i], offset};
    }
  }
}

void LyricsFetch::finish_with_result_(bool found) {
  this->release_body_();
  this->state_ = found ? State::READY : State::EMPTY;
  this->result_callback_.call(found);
}

void LyricsFetch::fail_transient_() {
  this->release_body_();
  if (this->retry_count_ < MAX_RETRIES) {
    this->retry_count_++;
    this->state_ = State::RETRY_WAIT;
    this->deadline_ms_ = millis() + RETRY_DELAY_MS;
    ESP_LOGD(TAG, "Retrying lyrics lookup in %" PRIu32 "ms", RETRY_DELAY_MS);
    return;
  }
  this->finish_with_result_(false);
}

void LyricsFetch::end_connection_() {
  if (this->downloader_) {
    this->downloader_->end();
    this->downloader_ = nullptr;
  }
}

void LyricsFetch::release_body_() {
  if (this->body_ != nullptr) {
    this->body_allocator_.deallocate(this->body_, this->body_capacity_);
    this->body_ = nullptr;
  }
  this->body_capacity_ = 0;
  this->body_used_ = 0;
}

void LyricsFetch::release_lines_() {
  if (this->text_arena_ != nullptr) {
    this->text_allocator_.deallocate(this->text_arena_, this->text_arena_capacity_);
    this->text_arena_ = nullptr;
  }
  if (this->entries_ != nullptr) {
    this->entry_allocator_.deallocate(this->entries_, this->max_lines_);
    this->entries_ = nullptr;
  }
  this->text_arena_capacity_ = 0;
  this->text_arena_used_ = 0;
  this->entry_count_ = 0;
}

}  // namespace lyrics_fetch
}  // namespace esphome
