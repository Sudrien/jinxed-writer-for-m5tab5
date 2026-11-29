/*
 * power.c -- power-off, the alarm, and the dark wake. See power.h.
 *
 * SPDX-License-Identifier: MIT
 */
#include "power.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lcd.h"
#include "mailcfg.h"
#include "nvs_handler.h"
#include "rtc8130.h"
#include "storage.h"
#include "tab5io.h"

#include "doclog.h"
#include "sender.h"
#include "settings.h"

static const char *TAG = "power";

#define NVS_NS          "jinxed"
#define NVS_WAKE_NAME   "wname"     /* the note open at power-off */
#define NVS_SENT_NAME   "sentname"
#define NVS_SENT_SEQ    "sentseq"
#define NVS_INTERVAL    "wakeint"   /* seconds, backed off on failure */
#define NVS_WAKE_LINE   "wline"     /* the last dark wake's result */
#define NVS_WAKE_AT     "wakeat"    /* u-jinxed-0030: RTC epoch the alarm was set for, 0 none */

#define PWROFF_BIT      (1u << 4)   /* expander 0x44 P4, PWROFF_PULSE */
#define PULSE_TRIES     (3)

/* A dark wake's own cap, over the send's MAILSEND_TIMEOUT_MS: the card,
 * the boot's NTP job ahead of us, then the send. Past it, off anyway. */
#define DARK_CAP_MS     (120 * 1000)
#define DARK_TEXT_MAX   (256 * 1024)    /* the editor's TEXT_MAX */

#define POWER_NAME_MAX        (64)

/* ---- the off switch ----------------------------------------------------- */

/* Read-modify-write one bit of a 0x44 register, as usbhost.c does. */
static esp_err_t exp2_bit(uint8_t reg, bool set)
{
    i2c_master_dev_handle_t d = tab5io_exp2();
    if (!d) return ESP_ERR_INVALID_STATE;
    uint8_t val = 0;
    esp_err_t err = i2c_master_transmit_receive(d, &reg, 1, &val, 1, 100);
    if (err != ESP_OK) return err;
    val = set ? (uint8_t)(val | PWROFF_BIT) : (uint8_t)(val & (uint8_t)~PWROFF_BIT);
    const uint8_t b[2] = { reg, val };
    return i2c_master_transmit(d, b, sizeof b, 100);
}

/* Spec 2, rule 6: output and out of high-Z, then the pulse; again if the
 * board is still running a second later. The alarm is already set as it
 * should be. */
static bool s_dark;     /* u-jinxed-0015: this boot is a dark wake: the panel was never lit */

static void pulse_off(void)
{
    if (!s_dark) lcd_backlight_set(0);  /* u-jinxed-0015: a dark wake has no LEDC to set */
    for (int i = 0; i < PULSE_TRIES; i++) {
        ESP_LOGW(TAG, "power off (try %d)", i + 1);
        exp2_bit(PI4IOE_REG_IO_DIR, true);
        exp2_bit(PI4IOE_REG_OUT_HIGH_Z, false);
        /* 0054: Defeatist's power_off_now(), M5Unified's toggle: ten
         * writes 50 ms apart, low first. On battery the PMS150 cuts the
         * rail somewhere in here and this never returns. */
        for (int t = 0; t < 10; t++) {
            exp2_bit(PI4IOE_REG_OUT_SET, t & 1);
            vTaskDelay(pdMS_TO_TICKS(50));
        }
        exp2_bit(PI4IOE_REG_OUT_SET, false);
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    ESP_LOGE(TAG, "still running after %d power-off tries", PULSE_TRIES);
}

/* ---- the idle steps (0054) ------------------------------------------- */

static const int k_secs[POWER_KINDS][POWER_STEPS - 1] = {
    { 15, 30, 60, 120 },                        /* Defeatist's screendim.h */
    { 30, 60, 120, 300 },                       /* its screenoff */
    { 15 * 60, 30 * 60, 60 * 60, 120 * 60 },    /* its powerdown.h */
};
static const char *const k_labels[POWER_KINDS][POWER_STEPS] = {
    { "Never", "15 s", "30 s", "1 min", "2 min" },
    { "Never", "30 s", "1 min", "2 min", "5 min" },
    { "Never", "15 min", "30 min", "1 h", "2 h" },
};
static const char *const k_keys[POWER_KINDS] = { "idledim", "idleoff", "idlepwr" };
static const uint8_t k_default[POWER_KINDS] = { 2, 3, 2 };
static int s_step[POWER_KINDS] = { -1, -1, -1 };

int power_step(int kind)
{
    if (kind < 0 || kind >= POWER_KINDS) return 0;
    if (s_step[kind] < 0) {
        uint8_t v = k_default[kind];
        nvsh_get_u8(NVS_NS, k_keys[kind], &v);
        s_step[kind] = v < POWER_STEPS ? v : k_default[kind];
    }
    return s_step[kind];
}

void power_set_step(int kind, int step)
{
    if (kind < 0 || kind >= POWER_KINDS || step < 0 || step >= POWER_STEPS) return;
    if (power_step(kind) == step) return;
    s_step[kind] = step;
    nvsh_set_u8(NVS_NS, k_keys[kind], (uint8_t)step);
}

const char *power_step_label(int kind, int step)
{
    if (kind < 0 || kind >= POWER_KINDS || step < 0 || step >= POWER_STEPS) return "";
    return k_labels[kind][step];
}

int power_idle_seconds(int kind)
{
    if (kind < 0 || kind >= POWER_KINDS) return 0;
    const int st = power_step(kind);
    const int s = st ? k_secs[kind][st - 1] : 0;
    if (!s || !kind) return s;
    const int before = power_idle_seconds(kind - 1);   /* never sooner than it */
    return s < before ? before : s;
}

/* ---- what has been sent ------------------------------------------------- */

static uint32_t interval(void)
{
    uint32_t s = POWER_INTERVAL_S;
    nvsh_get_u32(NVS_NS, NVS_INTERVAL, &s);
    if (s < POWER_INTERVAL_S || s > POWER_BACKOFF_MAX_S) s = POWER_INTERVAL_S;
    return s;
}

static void set_interval(uint32_t s)
{
    if (s != interval()) nvsh_set_u32(NVS_NS, NVS_INTERVAL, s);
}

static bool unsent(const char *name, uint32_t seq)
{
    if (!seq) return false;                 /* nothing written yet */
    char sent[POWER_NAME_MAX];
    size_t n = sizeof sent;
    uint32_t s = 0;
    if (nvsh_get_str(NVS_NS, NVS_SENT_NAME, sent, &n) != ESP_OK || strcmp(sent, name)) return true;
    if (nvsh_get_u32(NVS_NS, NVS_SENT_SEQ, &s) != ESP_OK) return true;
    return seq != s;        /* fewer is another card's log: send that too */
}

void power_note_sent(const char *name, uint32_t seq)
{
    if (!name || !seq) return;
    nvsh_set_str(NVS_NS, NVS_SENT_NAME, name);
    nvsh_set_u32(NVS_NS, NVS_SENT_SEQ, seq);
    set_interval(POWER_INTERVAL_S);
}

/* Several hundred bytes: off the stack (CLAUDE.md). */
static mailcfg_t s_cfg;

static bool mail_ready(void)
{
    const bool ok = mailcfg_load(NULL, &s_cfg);
    mailcfg_wipe(&s_cfg);
    return ok;
}

/* ---- the calls ---------------------------------------------------------- */

/* u-jinxed-0030: the alarm with the time it was set for, kept so a boot
 * can tell the alarm's own wake from a press after AF went stale. */
static bool alarm_arm(uint32_t secs)
{
    int64_t now = 0;
    const bool now_ok = rtc8130_read(&now);
    if (!rtc8130_alarm_arm(secs)) return false;
    nvsh_set_u32(NVS_NS, NVS_WAKE_AT, now_ok && now > 0 ? (uint32_t)(now + secs) : 0);
    return true;
}

static void alarm_off(void)
{
    rtc8130_alarm_off();
    nvsh_set_u32(NVS_NS, NVS_WAKE_AT, 0);
}

bool power_woke(void)
{
    return rtc8130_alarm_take();
}

/* The alarm matches at the minute after now + secs (rtc8130_alarm_arm
 * rounds up), and a boot takes a second or two: a wake of its own is
 * from a little before the target to a minute and a half after it. */
#define WAKE_EARLY_S    (60)
#define WAKE_LATE_S     (150)

bool power_wake_due(void)
{
    uint32_t at = 0;
    nvsh_get_u32(NVS_NS, NVS_WAKE_AT, &at);
    nvsh_set_u32(NVS_NS, NVS_WAKE_AT, 0);
    int64_t now = 0;
    if (!at || !rtc8130_read(&now)) {
        ESP_LOGI(TAG, "AF set; no time to check it against, taken as the alarm's wake");
        return true;
    }
    const int64_t d = now - (int64_t)at;
    if (d >= -WAKE_EARLY_S && d <= WAKE_LATE_S) return true;
    ESP_LOGW(TAG, "AF set, but the alarm was for %" PRId64 " s %s: a press, not the alarm; a normal boot",
             d < 0 ? -d : d, d < 0 ? "from now" : "ago");
    return false;
}

void power_off_idle(const char *name, uint32_t seq)
{
    if (name && name[0]) nvsh_set_str(NVS_NS, NVS_WAKE_NAME, name);
    const bool arm = name && unsent(name, seq) && mail_ready();
    /* A boot is a send point (spec 3): the interval runs from here. */
    if (arm && alarm_arm(interval())) {
        ESP_LOGI(TAG, "%s unsent through seq %lu; waking in %lu s", name,
                 (unsigned long)seq, (unsigned long)interval());
    } else {
        alarm_off();
    }
    pulse_off();
}

static void dark_line(const char *s)
{
    ESP_LOGI(TAG, "dark wake: %s", s);
    nvsh_set_str(NVS_NS, NVS_WAKE_LINE, s);
}

/* u-jinxed-0015: pulse_off() came back, so the board is still running:
 * on external power the PMS150 does not cut the rail. The dark wake used
 * to stop here for good -- no panel, no editor, its one error on the
 * serial line -- a board that looked off and was not, until its button.
 * Now the reason joins the wake line and the board restarts; the alarm is
 * already what it should be, so it boots normally, and the editor shows
 * the line on the status line as it shows a scheduled send's. */
#define WAKE_LINE_MAX   160             /* the editor's s_send_line */
static void not_off(void)
{
    char prev[WAKE_LINE_MAX];
    size_t n = sizeof prev;
    if (nvsh_get_str(NVS_NS, NVS_WAKE_LINE, prev, &n) != ESP_OK) prev[0] = '\0';
    char line[WAKE_LINE_MAX];
    snprintf(line, sizeof line, "%.100s%sdid not power off (external power?)", prev, prev[0] ? "; " : "");
    nvsh_set_str(NVS_NS, NVS_WAKE_LINE, line);
    ESP_LOGE(TAG, "dark wake: still running after the power-off pulse; restarting to say so");
    vTaskDelay(pdMS_TO_TICKS(100));     /* the line out of the UART first */
    esp_restart();
}

static void off_quiet(void)
{
    alarm_off();
    pulse_off();
    not_off();
}

static void off_backoff(void)
{
    uint32_t next = interval() * 2;
    if (next > POWER_BACKOFF_MAX_S) next = POWER_BACKOFF_MAX_S;
    set_interval(next);
    if (!alarm_arm(next)) alarm_off();
    pulse_off();
    not_off();
}

static bool past(int64_t t0)
{
    return esp_timer_get_time() - t0 > (int64_t)DARK_CAP_MS * 1000;
}

void power_dark_wake(void)
{
    s_dark = true;                      /* u-jinxed-0015 */
    const int64_t t0 = esp_timer_get_time();
    char name[POWER_NAME_MAX];
    size_t n = sizeof name;
    if (nvsh_get_str(NVS_NS, NVS_WAKE_NAME, name, &n) != ESP_OK || !name[0]) {
        dark_line("woke with no note to send");
        off_quiet();
    }
    if (!mail_ready()) off_quiet();         /* spec 2, rule 4: should not have armed */

    while (!storage_present(STORAGE_SD) && esp_timer_get_time() - t0 < 5 * 1000 * 1000) {
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    char *text = heap_caps_malloc(DARK_TEXT_MAX, MALLOC_CAP_SPIRAM);
    int64_t now = 0;
    const bool now_ok = rtc8130_read(&now);
    uint32_t len = 0;
    if (!storage_present(STORAGE_SD) || !text || doclog_init(DARK_TEXT_MAX) != ESP_OK ||
        doclog_open(name, text, &len, now, now_ok) != ESP_OK) {
        /* Nothing on the board can change while it is off; trying again
         * would find the same. The next power-on looks again. */
        dark_line("scheduled send: no card");
        off_quiet();
    }
    const uint32_t seq = doclog_seq();
    if (!unsent(name, seq)) off_quiet();    /* the card decides (spec 3) */

    /* The boot's NTP job holds the send task for a moment. */
    char line[160];
    while (sender_status(line, sizeof line) && !past(t0)) vTaskDelay(pdMS_TO_TICKS(200));
    char range[48], foot[DOCLOG_FOOT_MAX];
    snprintf(range, sizeof range, "seq 1-%lu, scheduled", (unsigned long)seq);
    const esp_app_desc_t *d = esp_app_get_description();
    doclog_footer(foot, settings_author(), now, now_ok, d ? d->version : NULL);
    if (past(t0) || !sender_send_doc(name, range, text, len, foot, doclog_copy_log)) {
        dark_line("scheduled send did not start");
        off_backoff();
    }
    vTaskDelay(pdMS_TO_TICKS(50));
    while (sender_status(line, sizeof line) && !past(t0)) vTaskDelay(pdMS_TO_TICKS(200));
    doclog_close();
    if (sender_sent()) {
        power_note_sent(name, seq);
        char shown[sizeof line + 16];
        snprintf(shown, sizeof shown, "scheduled: %s", line);
        dark_line(shown);
        off_quiet();
    }
    char shown[sizeof line + 16];
    snprintf(shown, sizeof shown, "scheduled: %s", past(t0) ? "timed out" : line);
    dark_line(shown);
    off_backoff();
}

bool power_wake_line(char *line, size_t size)
{
    size_t n = size;
    if (!size || nvsh_get_str(NVS_NS, NVS_WAKE_LINE, line, &n) != ESP_OK || !line[0]) return false;
    nvsh_erase_key(NVS_NS, NVS_WAKE_LINE);
    return true;
}
