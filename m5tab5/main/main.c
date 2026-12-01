/*
 * main.c -- jinxed writer, as a boxed app (0059).
 *
 * The writer is one ELF that runs in a feckless box: from this firmware's
 * own .bin (standalone.c, the whole of a launcher), or from any launcher
 * with a box, Avoidant's for one. Everything it does to the board is a
 * call the box answers: the panel and touch, the keyboard (feckless's
 * kbd.h, 9019), the card, NVS in the namespace the launcher gives it, the
 * network and mail for a send (9021), the clock and its wake alarm (9022).
 * What a launcher does once for every app -- NVS, the card, the USB port's
 * owner, the network stack -- it has done before this runs.
 *
 * SPDX-License-Identifier: MIT
 */
#include <sys/time.h>
#include <time.h>

#include "esp_app_desc.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "lcd.h"
#include "touch.h"
#include "rtc8130.h"
#include "tab5io.h"
#include "usbhost.h"

#include "feckless_abi.h"
#include "feckless_abi_network.h"
#include "feckless_abi_nvs.h"
#include "feckless_abi_storage.h"
#include "feckless_box.h"

#include "display.h"
#include "sender.h"
#include "editor.h"
#include "kbd.h"
#include "power.h"

static const char *TAG = "jinxed";

/*
 * 0048: the system clock from the RX8130, before the card is written.
 * FatFs stamps every file it writes from the system clock, which starts
 * at the epoch, so without this every note the Tab5 wrote was dated
 * 1980-01-01 -- FAT's first day -- in the notes page and on a computer.
 * Avoidant does the same at boot (its clock.c). Nothing is written
 * back: the RTC is never set here (spec 4). A time the chip cannot vouch
 * for (VLF), or one before 2026, is left alone, and files stay dated as
 * before rather than wrongly.
 */
#define CLOCK_FLOOR     1767225600LL    /* 2026-01-01 00:00 UTC */

static void clock_from_rtc(void)
{
    int64_t epoch;
    if (!rtc8130_read(&epoch) || epoch < CLOCK_FLOOR) {
        ESP_LOGW(TAG, "RTC time not trusted; files keep FAT's default date");
        return;
    }
    const struct timeval tv = { .tv_sec = (time_t)epoch };
    if (settimeofday(&tv, NULL) == 0) ESP_LOGI(TAG, "system clock from the RTC: %lld", (long long)epoch);
}

void app_main(void)
{
    /* The sections the writer calls through; a launcher that lacks one
     * refuses the ELF by its name, and one with no box refuses it by
     * feckless_abi_box_v1. */
    feckless_abi_require();
    feckless_abi_require_storage();
    feckless_abi_require_nvs();
    feckless_abi_require_network();
    feckless_abi_require_box();

    /* Where this program starts in the log -- above is the launcher's --
     * and what it was built from, so a log can be matched to a tree. A
     * warning, so it survives the info level turned down. Defeatist's and
     * Avoidant's line, in this program's name. */
    {
        const esp_app_desc_t *d = esp_app_get_description();
        ESP_LOGW(TAG, "=== Jinxed Writer === %s, IDF %s, built %s %s",
                 d ? d->version : "?", d ? d->idf_ver : "?",
                 d ? d->date : "?", d ? d->time : "?");
    }

    /* The bus and the expanders are the launcher's, up already; this
     * finds them so and returns ESP_OK. */
    ESP_ERROR_CHECK(tab5io_init());
    /* Timestamps for the log. Absent or VLF is not fatal: records are
     * marked untrusted instead (spec section 4). */
    if (!rtc8130_init(tab5io_bus())) ESP_LOGW(TAG, "no RTC; log times untrusted");
    /* 0051: AF read, cleared and AIE off before anything else (spec 2,
     * rule 5). Set, this boot is a scheduled send: dark, no display,
     * touch or keyboard (spec 3). A launcher does not read AF, so it is
     * this boot's whoever started first. */
    const bool af = power_woke();
    clock_from_rtc();
    /* u-jinxed-0030: and AF is this boot's, not one left from a wake
     * that did not happen -- else a press of the button is a dark wake. */
    const bool dark = af && power_wake_due();
    if (dark) {
        /* The send task, and nothing that lights or listens. The card is
         * the launcher's, mounted. */
        if (sender_init() != ESP_OK) ESP_LOGW(TAG, "no send task");
        power_dark_wake();
    }
    ESP_ERROR_CHECK(display_init());
    /* Touch after the panel (TP_RST rides on its reset write), turned
     * with the picture. Not fatal: the keyboard does everything. */
    if (touch_init(tab5io_bus(), LCD_H_RES, LCD_V_RES) == ESP_OK) {
        touch_set_rotation(display_rotation());
    } else {
        ESP_LOGW(TAG, "no touch panel");
    }

    /* The network's hooks and the send task. Nothing is powered until a
     * send asks. Not fatal: the device is a writer first. */
    if (sender_init() != ESP_OK) ESP_LOGW(TAG, "no send task; email is off");
    /* The keyboard: feckless's kbd.c, registered by the launcher at this
     * call, before or after the port is up (the launcher may have started
     * it already, and usbhost_start() is then nothing). */
    ESP_ERROR_CHECK(kbd_init());
    usbhost_start();

    ESP_ERROR_CHECK(editor_init());
    ESP_LOGI(TAG, "ready, %dx%d", gfx_w(), gfx_h());
    editor_run();
}
