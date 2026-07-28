// ── Export / Import ────────────────────────────────────────────────────

function backupExportScreenSizeSlug(value) {
  value = String(value || "").trim().toLowerCase();
  if (!value) return "screen";
  value = value.replace(/\binches\b/g, "inch").replace(/\bin\b/g, "inch");
  value = value.replace(/[^a-z0-9.]+/g, "-").replace(/^-+|-+$/g, "");
  return value || "screen";
}

function backupExportFileDate(value) {
  return value.getFullYear() + "-" +
    String(value.getMonth() + 1).padStart(2, "0") + "-" +
    String(value.getDate()).padStart(2, "0");
}

function backupExportFileName(value) {
  var date = value || new Date();
  return "espcontrol-" + backupExportScreenSizeSlug(CFG.screenSize) + "-" +
    backupExportFileDate(date) + ".json";
}

function buildBackupData() {
  return createBackupConfig({
    device: DEVICE_ID,
    slots: NUM_SLOTS,
    exported_at: new Date().toISOString(),
    grid: state.grid,
    sizes: state.sizes,
    button_order: serializeGrid(state.grid),
    button_on_color: state.onColor,
    buttons: state.buttons,
    subpages: state.subpages,
    settings: {
      indoor_temp_enable: state._indoorOn,
      outdoor_temp_enable: state._outdoorOn,
      clock_bar_temperature_entities: serializeClockBarTemperatureEntities(clockBarTemperatureEntities()),
      indoor_temp_entity: state.indoorEntity,
      outdoor_temp_entity: state.outdoorEntity,
      temperature_unit: normalizeTemperatureUnit(state.temperatureUnit),
      clock_bar: state.clockBarOn,
      clock_bar_time: state.clockBarTimeOn,
      network_status_icon: state.networkStatusOn,
      voice_services: state.voiceServicesOn,
      temperature_degree_symbol: state.temperatureDegreeSymbolOn,
      subpage_chevron: state.subpageChevronsOn,
      timezone: state.timezone,
      language: normalizeLanguage(state.language),
      clock_format: state.clockFormat,
      ntp_server_1: state.ntpServer1,
      ntp_server_2: state.ntpServer2,
      ntp_server_3: state.ntpServer3,
      screensaver_mode: getActiveScreensaverMode(),
      presence_sensor_entity: state.presenceEntity,
      media_player_sleep_prevention: state.mediaPlayerSleepPreventionOn,
      media_player_sleep_prevention_entity: state.coverArtMediaPlayerEntity,
      cover_art_screensaver: state.coverArtScreensaverOn,
      cover_art_lyrics: state.coverArtLyricsOn,
      cover_art_media_player_entity: state.coverArtMediaPlayerEntity,
      cover_art_attribute_conditions: state.coverArtAttributeConditions,
      cover_art_delay: state.coverArtDelay,
      cover_art_touch_pause: state.coverArtTouchPause,
      cover_art_track_overlay_duration: state.coverArtTrackOverlayDuration,
      cover_art_hide_external_input: state.coverArtHideExternalInputOn,
      home_assistant_artwork_port: normalizeHomeAssistantArtworkPort(state.coverArtHomeAssistantPort),
      screensaver_action: normalizeScreensaverAction(state.screensaverAction),
      clock_screensaver: state.clockScreensaverOn,
      clock_brightness: state.clockBrightnessDay,
      clock_brightness_day: state.clockBrightnessDay,
      clock_brightness_night: state.clockBrightnessNight,
      screensaver_dimmed_brightness: normalizeScreensaverDimmedBrightness(state.screensaverDimmedBrightness),
      screensaver_timeout: state.screensaverTimeout,
      home_screen_timeout: state.homeScreenTimeout,
      screen_rotation: state.screenRotation,
    },
    screen: {
      brightness_day: Math.round(state.brightnessDayVal),
      brightness_night: Math.round(state.brightnessNightVal),
      automatic_brightness: !!state.automaticBrightnessEnabled,
      brightness_dawn_time: normalizeTimeOfDay(state.brightnessDawnTime, "06:00"),
      brightness_dusk_time: normalizeTimeOfDay(state.brightnessDuskTime, "18:00"),
      schedule_trigger: normalizeScheduleTrigger(state.scheduleTrigger, state.scheduleEnabled),
      schedule_enabled: !!state.scheduleEnabled,
      schedule_on_hour: normalizeHour(state.scheduleOnHour, 6),
      schedule_off_hour: normalizeHour(state.scheduleOffHour, 23),
      schedule_mode: normalizeScheduleMode(state.scheduleMode),
      schedule_wake_timeout: normalizeScheduleWakeTimeout(state.scheduleWakeTimeout),
      schedule_wake_brightness: normalizeScheduleWakeBrightness(state.scheduleWakeBrightness),
      schedule_dimmed_brightness: normalizeScheduleDimmedBrightness(state.scheduleDimmedBrightness),
      schedule_clock_brightness: normalizeScheduleClockBrightness(state.scheduleClockBrightness),
      schedule_clock_text_color: normalizeHexColor(state.scheduleClockTextColor, "FFFFFF"),
    },
  });
}

function exportConfig() {
  var data = buildBackupData();
  var json = JSON.stringify(data, null, 2);
  var blob = new Blob([json], { type: "application/json" });
  var url = URL.createObjectURL(blob);
  var name = backupExportFileName();
  var a = document.createElement("a");
  a.href = url;
  a.download = name;
  document.body.appendChild(a);
  a.click();
  document.body.removeChild(a);
  URL.revokeObjectURL(url);
}

function importConfig() {
  var input = document.createElement("input");
  input.type = "file";
  input.accept = ".json";
  input.style.display = "none";

  function cleanupInput() {
    if (input.parentNode) input.parentNode.removeChild(input);
  }

  input.addEventListener("cancel", cleanupInput);
  input.addEventListener("change", function () {
    if (!input.files || !input.files[0]) {
      cleanupInput();
      return;
    }
    var reader = new FileReader();
    reader.onerror = function () {
      cleanupInput();
      showBanner("Invalid file \u2014 could not read backup", "error");
    };
    reader.onload = function () {
      var data;
      try { data = JSON.parse(reader.result); } catch (_) {
        showBanner("Invalid file \u2014 could not parse JSON", "error");
        cleanupInput();
        return;
      }
      cleanupInput();
      applyBackupData(data);
    };
    reader.readAsText(input.files[0]);
  });

  document.body.appendChild(input);
  input.click();
}

// Apply a parsed backup object to the device and the UI. Returns a promise
// that resolves to true when every setting posted without error.
function applyBackupData(data) {
  var importPostThrottleMs = 75;

  var backupPlan;
      try {
        backupPlan = planBackupImport(data, { device: DEVICE_ID, slots: NUM_SLOTS });
      } catch (e) {
        showBanner(e.backupMessage || "Invalid config file \u2014 missing required fields", "error");
        return Promise.reject(e);
      }
      for (var warningIdx = 0; warningIdx < backupPlan.warnings.length; warningIdx++) {
        showBanner(backupPlan.warnings[warningIdx], "warning");
      }

      setPostThrottle(importPostThrottleMs);
      resetPostQueueError();
      postText(entityName("button_on_color"), backupPlan.config.button_on_color);

      for (var i = 0; i < NUM_SLOTS; i++) {
        var b = backupPlan.buttons[i];
        var n = i + 1;
        state.buttons[i] = backupNormalizeButtonConfig(b);
        saveButtonConfig(n);
      }

      state.subpages = {};
      state.subpageRaw = {};
      for (var subpageKey in backupPlan.subpages) {
        state.subpages[subpageKey] = backupPlan.subpages[subpageKey];
        saveSubpageEntity(subpageKey);
      }

      postText(entityName("button_order"), backupPlan.button_order);
      applyImportedButtonOrder(backupPlan.button_order, backupPlan.importedSizes);
      state.onColor = backupPlan.config.button_on_color;

      if (els.setOnColor && els.setOnColor._syncColor) els.setOnColor._syncColor(state.onColor);

      if (backupPlan.settings) {
        var s = backupPlan.settings;
        var importedSettings = EspControlModel.normalizeBackupPanelSettings(s, {
          timezone: state.timezone,
          language: state.language,
          clockFormat: state.clockFormat,
          clockFormatOptions: state.clockFormatOptions,
          ntpDefaults: NTP_SERVER_DEFAULTS,
          ntpServer1: state.ntpServer1,
          ntpServer2: state.ntpServer2,
          ntpServer3: state.ntpServer3,
          coverArtHomeAssistantPort: state.coverArtHomeAssistantPort,
          screenRotationOptions: allScreenRotationOptions(),
        });

        state._clockBarTemperatureVisibilityReceived = true;
        state._outdoorOn = importedSettings.outdoorTempEnable;
        state._indoorOn = importedSettings.indoorTempEnable;
        applyClockBarTemperatureEntities(importedSettings.clockBarTemperatureEntities, false);
        postClockBarTemperatureEntities(serializeClockBarTemperatureEntities(importedSettings.clockBarTemperatureEntities));
        postSwitch(entityName("outdoor_temp_enable"), importedSettings.outdoorTempEnable);
        postSwitch(entityName("indoor_temp_enable"), importedSettings.indoorTempEnable);
        postText(entityName("outdoor_temp_entity"), importedSettings.outdoorTempEntity);
        postText(entityName("indoor_temp_entity"), importedSettings.indoorTempEntity);
        postClockBar(importedSettings.clockBar);
        postClockBarTime(importedSettings.clockBarTime);
        postNetworkStatusIcon(importedSettings.networkStatusIcon);
        if (CFG.features && CFG.features.voiceServices) postVoiceServices(importedSettings.voiceServices);
        postTemperatureDegreeSymbol(importedSettings.temperatureDegreeSymbol);
        postSubpageChevron(importedSettings.subpageChevron);
        var importedTimezone = importedSettings.timezone;
        var importedTemperatureUnit = importedSettings.temperatureUnit;
        var importedLanguage = importedSettings.language;
        var importedClockFormat = importedSettings.clockFormat;
        var hasNtpServer1 = importedSettings.hasNtpServer1;
        var hasNtpServer2 = importedSettings.hasNtpServer2;
        var hasNtpServer3 = importedSettings.hasNtpServer3;
        var importedNtpServer1 = importedSettings.ntpServer1;
        var importedNtpServer2 = importedSettings.ntpServer2;
        var importedNtpServer3 = importedSettings.ntpServer3;
        if (s.timezone) postSelect(entityName("screen_timezone"), importedTimezone);
        if (s.language) postSelect(entityName("screen_language"), importedLanguage);
        postSelect(entityName("screen_temperature_unit"), importedTemperatureUnit);
        if (s.clock_format) postSelect(entityName("screen_clock_format"), importedClockFormat);
        if (hasNtpServer1) {
          postText(entityName("screen_ntp_server_1"), importedNtpServer1);
        }
        if (hasNtpServer2) {
          postText(entityName("screen_ntp_server_2"), importedNtpServer2);
        }
        if (hasNtpServer3) {
          postText(entityName("screen_ntp_server_3"), importedNtpServer3);
        }
        var importedScreensaverMode = importedSettings.screensaverMode;
        postText(entityName("screensaver_mode"), importedScreensaverMode);
        postText(entityName("presence_sensor_entity"), importedSettings.presenceSensorEntity);
        postSwitch(entityName("screen_saver_media_player_sleep_prevention"), importedSettings.mediaPlayerSleepPrevention);
        postSwitch(entityName("screen_saver_cover_art"), importedSettings.coverArtScreensaver);
        postSwitch(entityName("screen_saver_cover_art_lyrics"), importedSettings.coverArtLyrics);
        postText(entityName("screen_saver_cover_art_entity"), importedSettings.coverArtMediaPlayerEntity);
        postText(entityName("screen_saver_cover_art_conditions"), importedSettings.coverArtAttributeConditions);
        postCoverArtDelay(importedSettings.coverArtDelay);
        postCoverArtTouchPause(importedSettings.coverArtTouchPause);
        postCoverArtTrackOverlayDuration(importedSettings.coverArtTrackOverlayDuration);
        postCoverArtHideExternalInput(importedSettings.coverArtHideExternalInput);
        postHomeAssistantArtworkPort(importedSettings.coverArtHomeAssistantPort);
        var importedScreensaverAction = importedSettings.screensaverAction;
        var importedScreensaverDimmedBrightness = importedSettings.screensaverDimmedBrightness;
        var importedClockBrightnessDay = importedSettings.clockBrightnessDay;
        var importedClockBrightnessNight = importedSettings.clockBrightnessNight;
        postScreensaverAction(importedScreensaverAction);
        postSwitch(entityName("screen_saver_clock"), importedScreensaverAction === "clock");
        postClockBrightnessDay(importedClockBrightnessDay);
        postClockBrightnessNight(importedClockBrightnessNight);
        postScreensaverDimmedBrightness(importedScreensaverDimmedBrightness);
        postScreensaverTimeout(importedSettings.screensaverTimeout);
        postNumber(entityName("home_screen_timeout"), importedSettings.homeScreenTimeout);
        var importedScreenRotation = importedSettings.screenRotation;
        if (CFG.features && CFG.features.screenRotation) postSelect(entityName("screen_rotation"), importedScreenRotation);
        state.clockBarTemperatureEntities = importedSettings.clockBarTemperatureEntities;
        state._clockBarTemperatureEntitiesReceived = true;
        state._indoorOn = importedSettings.indoorTempEnable;
        state._outdoorOn = importedSettings.outdoorTempEnable;
        state.indoorEntity = importedSettings.indoorTempEntity;
        state.outdoorEntity = importedSettings.outdoorTempEntity;
        state.temperatureUnit = importedTemperatureUnit;
        state.clockBarOn = importedSettings.clockBar;
        state.clockBarTimeOn = importedSettings.clockBarTime;
        state.networkStatusOn = importedSettings.networkStatusIcon;
        state.voiceServicesOn = importedSettings.voiceServices;
        state.temperatureDegreeSymbolOn = importedSettings.temperatureDegreeSymbol;
        state.subpageChevronsOn = importedSettings.subpageChevron;
        state.timezone = importedTimezone;
        state.language = importedLanguage;
        state.clockFormat = importedClockFormat;
        state.ntpServer1 = importedNtpServer1;
        state.ntpServer2 = importedNtpServer2;
        state.ntpServer3 = importedNtpServer3;
        state.customNtpServers = hasCustomNtpServers();
        state.screensaverMode = importedScreensaverMode;
        state._screensaverModeReceived = true;
        state.presenceEntity = importedSettings.presenceSensorEntity;
        state.mediaPlayerSleepPreventionOn = importedSettings.mediaPlayerSleepPrevention;
        state.mediaPlayerSleepPreventionEntity = importedSettings.coverArtMediaPlayerEntity;
        state.coverArtScreensaverOn = importedSettings.coverArtScreensaver;
        state.coverArtLyricsOn = importedSettings.coverArtLyrics;
        state.coverArtMediaPlayerEntity = importedSettings.coverArtMediaPlayerEntity;
        state.coverArtAttributeConditions = importedSettings.coverArtAttributeConditions;
        state.coverArtDelay = importedSettings.coverArtDelay;
        state.coverArtTouchPause = importedSettings.coverArtTouchPause;
        state.coverArtTrackOverlayDuration = importedSettings.coverArtTrackOverlayDuration;
        state.coverArtHideExternalInputOn = importedSettings.coverArtHideExternalInput;
        state.coverArtHomeAssistantPort = importedSettings.coverArtHomeAssistantPort;
        state.screensaverAction = importedScreensaverAction;
        state._screensaverActionReceived = true;
        state.clockScreensaverOn = importedScreensaverAction === "clock";
        state.clockBrightnessDay = importedClockBrightnessDay;
        state.clockBrightnessNight = importedClockBrightnessNight;
        state.screensaverDimmedBrightness = importedScreensaverDimmedBrightness;
        state.screensaverTimeout = importedSettings.screensaverTimeout;
        state.homeScreenTimeout = importedSettings.homeScreenTimeout;
        state.screenRotation = importedScreenRotation;

        syncTemperatureUi();
        syncClockBarUi();
        if (els.setTemperatureUnit) els.setTemperatureUnit.value = state.temperatureUnit;
        syncInput(els.setPresence, state.presenceEntity);
        syncMediaPlayerSleepPreventionUi();
        syncInput(els.setCoverArtMediaPlayer, state.coverArtMediaPlayerEntity);
        syncInput(els.setCoverArtConditions, state.coverArtAttributeConditions);
        syncCoverArtScreensaverUi();
        if (els.setTimezone) els.setTimezone.value = state.timezone;
        syncLanguageSelect();
        if (els.setClockFormat) els.setClockFormat.value = state.clockFormat;
        syncNtpServerUi();
        syncClockScreensaverControls();
        syncScreensaverTimeoutUi();
        syncIdleUi();
        if (els.setScreenRotation) els.setScreenRotation.value = state.screenRotation;
        syncPreviewOrientation();
        if (els.setSsMode) els.setSsMode(getActiveScreensaverMode());
        updateTempPreview();

      }

      var screenSettings = backupPlan.screen;
      if (screenSettings) {
        var importedScreenSettings = EspControlModel.normalizeBackupScreenSettings(screenSettings, {
          scheduleWakeBrightness: state.scheduleWakeBrightness,
          scheduleDimmedBrightness: state.scheduleDimmedBrightness,
          scheduleClockBrightness: state.scheduleClockBrightness,
          scheduleClockTextColor: state.scheduleClockTextColor,
        });
        state.brightnessDayVal = importedScreenSettings.brightnessDayVal;
        state.brightnessNightVal = importedScreenSettings.brightnessNightVal;
        state.automaticBrightnessEnabled = importedScreenSettings.automaticBrightnessEnabled;
        state.brightnessDawnTime = importedScreenSettings.brightnessDawnTime;
        state.brightnessDuskTime = importedScreenSettings.brightnessDuskTime;
        state.scheduleTrigger = importedScreenSettings.scheduleTrigger;
        state.scheduleEnabled = importedScreenSettings.scheduleEnabled;
        state.scheduleOnHour = importedScreenSettings.scheduleOnHour;
        state.scheduleOffHour = importedScreenSettings.scheduleOffHour;
        state.scheduleMode = importedScreenSettings.scheduleMode;
        state.scheduleWakeTimeout = importedScreenSettings.scheduleWakeTimeout;
        state.scheduleWakeBrightness = importedScreenSettings.scheduleWakeBrightness;
        state.scheduleDimmedBrightness = importedScreenSettings.scheduleDimmedBrightness;
        state.scheduleClockBrightness = importedScreenSettings.scheduleClockBrightness;
        state.scheduleClockTextColor = importedScreenSettings.scheduleClockTextColor;

        postNumber(entityName("screen_daytime_brightness"), state.brightnessDayVal);
        postNumber(entityName("screen_nighttime_brightness"), state.brightnessNightVal);
        postAutomaticBrightnessEnabled(state.automaticBrightnessEnabled);
        postBrightnessDawnTime(state.brightnessDawnTime);
        postBrightnessDuskTime(state.brightnessDuskTime);
        postScreenScheduleTrigger(state.scheduleTrigger);
        postScreenScheduleOnHour(state.scheduleOnHour);
        postScreenScheduleOffHour(state.scheduleOffHour);
        postScreenScheduleMode(state.scheduleMode);
        postScreenScheduleWakeTimeout(state.scheduleWakeTimeout);
        postScreenScheduleWakeBrightness(state.scheduleWakeBrightness);
        postScreenScheduleDimmedBrightness(state.scheduleDimmedBrightness);
        postScreenScheduleClockBrightness(state.scheduleClockBrightness);
        postText(entityName("screen_schedule_clock_text_color"), state.scheduleClockTextColor);
        postScreenScheduleEnabled(state.scheduleEnabled);

        if (els.setDayBrightness) {
          els.setDayBrightness.value = state.brightnessDayVal;
          els.setDayBrightnessVal.textContent = Math.round(state.brightnessDayVal) + "%";
        }
        if (els.setNightBrightness) {
          els.setNightBrightness.value = state.brightnessNightVal;
          els.setNightBrightnessVal.textContent = Math.round(state.brightnessNightVal) + "%";
        }
        syncScreenScheduleUi();
      }

      state.selectedSlots = [];
      state.lastClickedSlot = -1;
      renderPreview();
      renderButtonSettings();
      switchTab("screen");
      setPostThrottle(0);
      return postQueueIdle().then(function () {
        var ok = !postQueueHadError();
        if (ok) showBanner("Configuration imported successfully", "success");
        return ok;
      });
}

// ── GitHub sync ────────────────────────────────────────────────────────
// The token lives only in this browser's localStorage; it goes straight from
// the browser to api.github.com over HTTPS and never reaches the panel.

var GITHUB_SYNC_LS_KEY = "espcontrol.githubSync";

function githubSyncLoadConfig() {
  try {
    var raw = window.localStorage.getItem(GITHUB_SYNC_LS_KEY);
    return raw ? (JSON.parse(raw) || {}) : {};
  } catch (_) {
    return {};
  }
}

function githubSyncSaveConfig(cfg) {
  try {
    window.localStorage.setItem(GITHUB_SYNC_LS_KEY, JSON.stringify(cfg || {}));
  } catch (_) {}
}

function githubSyncDefaultPath() {
  var slug = (typeof DEVICE_ID !== "undefined" && DEVICE_ID) ? DEVICE_ID : "espcontrol";
  return slug + ".json";
}

function githubB64Encode(text) {
  var bytes = new TextEncoder().encode(text);
  var binary = "";
  for (var i = 0; i < bytes.length; i++) binary += String.fromCharCode(bytes[i]);
  return btoa(binary);
}

function githubB64Decode(b64) {
  var binary = atob(String(b64).replace(/\s+/g, ""));
  var bytes = new Uint8Array(binary.length);
  for (var i = 0; i < binary.length; i++) bytes[i] = binary.charCodeAt(i);
  return new TextDecoder().decode(bytes);
}

function githubEncodePath(path) {
  return String(path).split("/").map(function (segment) {
    return encodeURIComponent(segment);
  }).join("/");
}

function githubApiRequest(method, url, token, body) {
  return fetch(url, {
    method: method,
    headers: {
      "Authorization": "Bearer " + token,
      "Accept": "application/vnd.github+json",
      "X-GitHub-Api-Version": "2022-11-28",
    },
    body: body ? JSON.stringify(body) : undefined,
  }).then(function (resp) {
    if (resp.status === 404 && method === "GET") return null;
    return resp.json().then(function (json) {
      if (!resp.ok) {
        throw new Error((json && json.message) ? json.message : ("HTTP " + resp.status));
      }
      return json;
    }, function () {
      if (!resp.ok) throw new Error("HTTP " + resp.status);
      return null;
    });
  });
}

function githubSyncResolve() {
  var cfg = githubSyncLoadConfig();
  var repo = (cfg.repo || "").trim();
  var token = (cfg.token || "").trim();
  if (!repo || repo.indexOf("/") < 0) {
    showBanner("Enter a valid repository (owner/repo) under GitHub sync first", "error");
    return null;
  }
  if (!token) {
    showBanner("Enter a GitHub token under GitHub sync first", "error");
    return null;
  }
  return {
    repo: repo,
    token: token,
    path: (cfg.path || "").trim() || githubSyncDefaultPath(),
    branch: (cfg.branch || "").trim() || "main",
  };
}

// True when repo (owner/repo) and token are both filled in — used to decide
// whether an "Apply Configuration" press should also auto-push to GitHub.
function githubSyncIsConfigured() {
  var cfg = githubSyncLoadConfig();
  var repo = (cfg.repo || "").trim();
  var token = (cfg.token || "").trim();
  return repo.indexOf("/") > 0 && !!token;
}

// Inline button feedback so the result is visible right where the user clicked
// (the top banner is easy to miss when scrolled down to the Backup card).
function githubSyncButtonBusy(btn, label) {
  if (!btn) return;
  if (btn.getAttribute("data-sync-original") == null) {
    btn.setAttribute("data-sync-original", btn.innerHTML);
  }
  clearTimeout(btn._syncResetTimer);
  btn.disabled = true;
  btn.innerHTML = '<span class="mdi mdi-loading mdi-spin"></span>' + label;
}

function githubSyncButtonResult(btn, ok, label) {
  if (!btn) return;
  var original = btn.getAttribute("data-sync-original");
  btn.disabled = false;
  btn.style.color = ok ? "#1a7f37" : "#cf222e";
  btn.innerHTML = '<span class="mdi ' + (ok ? "mdi-check-circle" : "mdi-alert-circle") +
    '"></span>' + label;
  clearTimeout(btn._syncResetTimer);
  btn._syncResetTimer = setTimeout(function () {
    btn.style.color = "";
    if (original != null) btn.innerHTML = original;
    btn.removeAttribute("data-sync-original");
  }, 3500);
}

// Stable, key-sorted stringify so two configs that differ only in key order
// still compare equal (arrays keep their order — button order is significant).
function githubStableStringify(value) {
  if (value === null || typeof value !== "object") return JSON.stringify(value);
  if (Array.isArray(value)) {
    return "[" + value.map(githubStableStringify).join(",") + "]";
  }
  var keys = Object.keys(value).sort();
  return "{" + keys.map(function (k) {
    return JSON.stringify(k) + ":" + githubStableStringify(value[k]);
  }).join(",") + "}";
}

// Signature of a backup that ignores the volatile exported_at timestamp, so an
// unchanged configuration produces the same signature on every Apply.
function githubConfigSignature(data) {
  if (!data || typeof data !== "object") return "";
  var copy = {};
  for (var k in data) {
    if (k !== "exported_at" && Object.prototype.hasOwnProperty.call(data, k)) copy[k] = data[k];
  }
  return githubStableStringify(copy);
}

function githubSyncPush(btn) {
  var cfg = githubSyncResolve();
  if (!cfg) return Promise.resolve(false);
  githubSyncButtonBusy(btn, "Pushing…");
  var apiUrl = "https://api.github.com/repos/" + cfg.repo + "/contents/" + githubEncodePath(cfg.path);
  var data = buildBackupData();
  return githubApiRequest("GET", apiUrl + "?ref=" + encodeURIComponent(cfg.branch), cfg.token).then(function (existing) {
    // Skip the commit when the repo already holds an identical config.
    if (existing && existing.content) {
      var remote = null;
      try { remote = JSON.parse(githubB64Decode(existing.content)); } catch (_) { remote = null; }
      if (remote && githubConfigSignature(remote) === githubConfigSignature(data)) {
        showBanner("GitHub already up to date — no changes to push", "success");
        githubSyncButtonResult(btn, true, "Up to date");
        return "unchanged";
      }
    }
    var payload = {
      message: "Update panel config " + new Date().toISOString(),
      content: githubB64Encode(JSON.stringify(data, null, 2)),
      branch: cfg.branch,
    };
    if (existing && existing.sha) payload.sha = existing.sha;
    return githubApiRequest("PUT", apiUrl, cfg.token, payload).then(function () {
      showBanner("Configuration pushed to GitHub", "success");
      githubSyncButtonResult(btn, true, "Pushed ✓");
      return true;
    });
  }).catch(function (err) {
    showBanner("Push to GitHub failed: " + ((err && err.message) || "unknown error"), "error");
    githubSyncButtonResult(btn, false, "Push failed");
    return false;
  });
}

function githubSyncImport(btn) {
  var cfg = githubSyncResolve();
  if (!cfg) return;
  githubSyncButtonBusy(btn, "Importing…");
  var apiUrl = "https://api.github.com/repos/" + cfg.repo + "/contents/" +
    githubEncodePath(cfg.path) + "?ref=" + encodeURIComponent(cfg.branch);
  githubApiRequest("GET", apiUrl, cfg.token).then(function (file) {
    if (!file || !file.content) throw new Error("Backup file not found in the repository");
    var data;
    try {
      data = JSON.parse(githubB64Decode(file.content));
    } catch (_) {
      throw new Error("Backup file is not valid JSON");
    }
    return applyBackupData(data);
  }).then(function (ok) {
    if (ok === false) {
      githubSyncButtonResult(btn, false, "Import failed");
      return;
    }
    githubSyncButtonResult(btn, true, "Imported ✓");
    showBanner("Configuration imported — reloading…", "success");
    setTimeout(function () { window.location.reload(); }, 1500);
  }).catch(function (err) {
    showBanner("Import from GitHub failed: " + ((err && err.message) || "unknown error"), "error");
    githubSyncButtonResult(btn, false, "Import failed");
  });
}
