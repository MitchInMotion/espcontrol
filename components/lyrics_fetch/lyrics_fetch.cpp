#include "lyrics_fetch.h"

#include <algorithm>
#include <cctype>
#include <cinttypes>

#include "esphome/components/json/json_util.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome {
namespace lyrics_fetch {

static const char *const TAG = "lyrics_fetch";
static const char *const LRCLIB_GET_URL = "https://lrclib.net/api/get";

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

static void trim_in_place(std::string &value) {
  size_t start = value.find_first_not_of(" \t\r");
  if (start == std::string::npos) {
    value.clear();
    return;
  }
  size_t end = value.find_last_not_of(" \t\r");
  value = value.substr(start, end - start + 1);
}

// Parse an LRC time tag body such as "01:23.45", "01:23.456" or "01:23".
static bool parse_lrc_timestamp(const std::string &tag, uint32_t &out_ms) {
  size_t colon = tag.find(':');
  if (colon == std::string::npos || colon == 0) return false;
  for (size_t i = 0; i < colon; i++) {
    if (!isdigit((unsigned char) tag[i])) return false;
  }
  uint32_t minutes = 0;
  for (size_t i = 0; i < colon; i++) minutes = minutes * 10 + (tag[i] - '0');

  size_t pos = colon + 1;
  uint32_t seconds = 0;
  size_t sec_digits = 0;
  while (pos < tag.size() && isdigit((unsigned char) tag[pos])) {
    seconds = seconds * 10 + (tag[pos] - '0');
    pos++;
    sec_digits++;
  }
  if (sec_digits == 0 || sec_digits > 2 || seconds >= 60) return false;

  uint32_t fraction_ms = 0;
  if (pos < tag.size()) {
    if (tag[pos] != '.' && tag[pos] != ':') return false;
    pos++;
    uint32_t scale = 100;
    size_t frac_digits = 0;
    while (pos < tag.size() && isdigit((unsigned char) tag[pos]) && frac_digits < 3) {
      fraction_ms += (tag[pos] - '0') * scale;
      scale /= 10;
      pos++;
      frac_digits++;
    }
    while (pos < tag.size() && isdigit((unsigned char) tag[pos])) pos++;
    if (frac_digits == 0 || pos != tag.size()) return false;
  }

  out_ms = (minutes * 60 + seconds) * 1000 + fraction_ms;
  return true;
}

void LyricsFetch::dump_config() {
  ESP_LOGCONFIG(TAG, "Lyrics Fetch (LRCLIB):");
  ESP_LOGCONFIG(TAG, "  Max lines: %zu", this->max_lines_);
  ESP_LOGCONFIG(TAG, "  Max response bytes: %zu", this->max_response_bytes_);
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
  this->lines_.clear();
  this->lines_.shrink_to_fit();
  this->instrumental_ = false;
  this->retry_count_ = 0;
  this->track_key_ = key;
  this->artist_ = artist;
  this->title_ = title;
  this->album_ = album;
  this->duration_s_ = duration_s;
  this->state_ = State::DEBOUNCE;
  this->deadline_ms_ = millis() + DEBOUNCE_MS;
  this->enable_loop();
  ESP_LOGD(TAG, "Track changed; lyrics lookup armed");
  return true;
}

void LyricsFetch::clear() {
  this->end_connection_();
  this->release_body_();
  this->lines_.clear();
  this->lines_.shrink_to_fit();
  this->instrumental_ = false;
  this->retry_count_ = 0;
  this->track_key_.clear();
  this->artist_.clear();
  this->title_.clear();
  this->album_.clear();
  this->duration_s_ = 0;
  this->state_ = State::IDLE;
}

const std::string &LyricsFetch::line_text(int index) const {
  static const std::string empty{};
  if (index < 0 || (size_t) index >= this->lines_.size()) return empty;
  return this->lines_[(size_t) index].text;
}

int LyricsFetch::line_index_for(float position_s) const {
  if (this->lines_.empty() || position_s < 0.0f) return -1;
  uint32_t position_ms = (uint32_t) (position_s * 1000.0f);
  int low = 0;
  int high = (int) this->lines_.size() - 1;
  int result = -1;
  while (low <= high) {
    int mid = (low + high) / 2;
    if (this->lines_[(size_t) mid].time_ms <= position_ms) {
      result = mid;
      low = mid + 1;
    } else {
      high = mid - 1;
    }
  }
  return result;
}

std::string LyricsFetch::build_url_() const {
  std::string url = LRCLIB_GET_URL;
  url += "?artist_name=" + url_encode(this->artist_);
  url += "&track_name=" + url_encode(this->title_);
  if (!this->album_.empty()) {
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
    ESP_LOGD(TAG, "No lyrics found for this track (HTTP 404)");
    this->end_connection_();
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

  this->body_.clear();
  this->body_.reserve(content_length > 0 ? content_length : 4096);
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
      this->begin_fetch_();
      return;

    case State::RETRY_WAIT:
      if ((int32_t) (millis() - this->deadline_ms_) < 0) return;
      this->begin_fetch_();
      return;

    case State::READ: {
      if (this->downloader_ == nullptr) {
        this->fail_transient_();
        return;
      }
      uint8_t chunk[512];
      int len = this->downloader_->read(chunk, sizeof(chunk));
      if (len > 0) {
        this->last_data_ms_ = millis();
        if (this->body_.size() + (size_t) len > this->max_response_bytes_) {
          ESP_LOGW(TAG, "Lyrics response exceeded %zu bytes; aborting", this->max_response_bytes_);
          this->end_connection_();
          this->finish_with_result_(false);
          return;
        }
        this->body_.append((const char *) chunk, (size_t) len);
        return;
      }
      if (len < 0) {
        ESP_LOGW(TAG, "Lyrics download failed while reading: %d", len);
        this->end_connection_();
        this->fail_transient_();
        return;
      }
      if (this->downloader_->is_read_complete()) {
        this->end_connection_();
        bool found = this->parse_response_();
        this->finish_with_result_(found);
        return;
      }
      if (millis() - this->last_data_ms_ > READ_STALL_TIMEOUT_MS) {
        ESP_LOGW(TAG, "Lyrics download stalled (buffered %zu bytes)", this->body_.size());
        this->end_connection_();
        this->fail_transient_();
        return;
      }
      return;
    }
  }
}

bool LyricsFetch::parse_response_() {
  if (this->body_.empty()) {
    return false;
  }
  bool parsed = json::parse_json(this->body_, [this](JsonObject root) -> bool {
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
    return false;
  }
  if (!this->lines_.empty()) {
    std::stable_sort(this->lines_.begin(), this->lines_.end(),
                     [](const LyricLine &a, const LyricLine &b) { return a.time_ms < b.time_ms; });
    ESP_LOGI(TAG, "Loaded %zu synced lyric lines", this->lines_.size());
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
  std::string text(synced);
  size_t total_text_bytes = 0;
  size_t line_start = 0;
  while (line_start <= text.size() && this->lines_.size() < this->max_lines_) {
    size_t line_end = text.find('\n', line_start);
    std::string line =
        text.substr(line_start, line_end == std::string::npos ? std::string::npos : line_end - line_start);
    line_start = line_end == std::string::npos ? text.size() + 1 : line_end + 1;

    // Collect the leading time tags; lines without one (LRC metadata such as
    // [ar:...] or stray text) are skipped entirely.
    std::vector<uint32_t> stamps;
    size_t pos = 0;
    while (pos < line.size() && line[pos] == '[') {
      size_t close = line.find(']', pos);
      if (close == std::string::npos) break;
      uint32_t stamp_ms;
      if (!parse_lrc_timestamp(line.substr(pos + 1, close - pos - 1), stamp_ms)) break;
      stamps.push_back(stamp_ms);
      pos = close + 1;
    }
    if (stamps.empty()) continue;

    std::string content = line.substr(pos);
    trim_in_place(content);
    if (total_text_bytes + content.size() > MAX_TOTAL_TEXT_BYTES) {
      ESP_LOGW(TAG, "Lyrics text cap reached; truncating at %zu lines", this->lines_.size());
      return;
    }
    total_text_bytes += content.size();
    for (uint32_t stamp_ms : stamps) {
      if (this->lines_.size() >= this->max_lines_) return;
      this->lines_.push_back(LyricLine{stamp_ms, content});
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
  this->body_.clear();
  this->body_.shrink_to_fit();
}

}  // namespace lyrics_fetch
}  // namespace esphome
