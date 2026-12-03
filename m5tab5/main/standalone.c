/*
 * standalone.c -- the .bin's app_main: the whole of a launcher, for the
 * writer's ELF (0059).
 *
 * The board as a launcher brings it up -- NVS, the I2C bus and expanders,
 * the USB port's owner, the card, the network stack with the saved
 * networks -- then the writer's ELF (build/elf/jinxed_writer.app.elf,
 * embedded) loaded into a feckless box with feckless_box_calls_v1()'s
 * table and run on core 1, the USB host, the card and the panel's
 * interrupts on core 0 (u-jinxed-0011). It is the same ELF any launcher
 * with a box runs, and this file does for it no more than one would:
 *
 *   - NVS in the namespace "jinxed" only, the writer's settings and its
 *     mail account (0059: the account moved there from "feckless_mail",
 *     once, below, so a launcher that gives an app its own namespace
 *     gives it its account too);
 *   - writes on the card held to /sd/jinxed (u-jinxed-0012's filter);
 *   - at the end, what the writer asked for (feckless_box_end_wish()):
 *     a power off is done here, since the pulse is I2C the box does not
 *     give an app; anything else restarts into the writer again.
 *
 * The panel is the writer's to start: a dark wake (a scheduled send)
 * never lights it. The box leaves HOST_KEEP of PSRAM for it and for the
 * send's copies (feckless's box_mail.c).
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "driver/i2c_master.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "feckless_box_calls.h"
#include "feckless_launcher.h"      /* 0063 */
#include "feckless_net.h"
#include "feckless_umode_idf.h"
#include "feckless_umode_load.h"
#include "lcd.h"
#include "mailcfg.h"
#include "nvs_handler.h"
#include "storage.h"
#include "storage_io.h"
#include "tab5io.h"
#include "usbhost.h"

static const char *TAG = "jinxed_bin";

extern const uint8_t elf_start[] asm("_binary_jinxed_writer_app_elf_start");
extern const uint8_t elf_end[]   asm("_binary_jinxed_writer_app_elf_end");

#define APP_NS      "jinxed"
#define APP_ROOT    "/sd/jinxed"
#define NET_NS_OLD  "defeatist"     /* u-jinxed-0032: the saved networks' old namespace */

/* The box: the editor's buffers (TEXT_MAX six times over, the undo arena,
 * about 4.5 MB) and the dictionary's sections, which spell.c reads into
 * it, with room to spare. What is left of PSRAM is the host's: the panel's
 * framebuffer and shadow, and a send's copies of the text and its log. */
#define BOX_MAX     (16u << 20)
#define HOST_KEEP   (8u << 20)
#define BOX_STACK   (64u * 1024u)
#define BOX_CORE    (1)

/* u-jinxed-0012: a write is allowed at APP_ROOT or below it, with no ".."
 * segment. FatFs's paths are its drive's ("0:/..."), so every FatFs write
 * is refused; the writer does not call FatFs. Reads are not filtered. */
static bool may_write(const char *p)
{
    const size_t r = sizeof APP_ROOT - 1;
    if (strncmp(p, APP_ROOT, r) != 0 || (p[r] != '\0' && p[r] != '/')) return false;
    for (const char *s = p; *s;) {
        while (*s == '/') s++;
        const char *e = s;
        while (*e && *e != '/') e++;
        if (e - s == 2 && s[0] == '.' && s[1] == '.') return false;
        s = e;
    }
    return true;
}

/* 0059: the mail account from feckless_mail's shared namespace into the
 * writer's, once: the writer reads it from its own now, which is the
 * namespace any launcher gives it. The shared copy is left as it was. */
static void mail_account_move(void)
{
    mailcfg_t c;
    if (mailcfg_load(APP_NS, &c)) {
        mailcfg_wipe(&c);
        return;
    }
    if (mailcfg_load(NULL, &c)) {
        const esp_err_t e = mailcfg_save(APP_NS, &c);
        ESP_LOGI(TAG, "mail account moved into \"%s\": %s", APP_NS, esp_err_to_name(e));
    }
    mailcfg_wipe(&c);
}

/* The power-off pulse (Defeatist's power_off_now(), M5Unified's toggle):
 * P4 of the expander at 0x44, ten writes 50 ms apart. On battery the
 * PMS150 cuts the rail somewhere in the loop; on external power it holds
 * it, and deep sleep takes the SoC dark instead. */
#define PWROFF_BIT      (1u << 4)
#define PWROFF_I2C_MS   (1000)

static void power_off(void)
{
    ESP_LOGW(TAG, "powering off, as the writer asked");
    lcd_backlight_set(0);
    i2c_master_dev_handle_t exp2 = tab5io_exp2();
    if (exp2) {
        const uint8_t setup[][2] = {
            { PI4IOE_REG_IO_DIR,     1 },     /* output        */
            { PI4IOE_REG_OUT_HIGH_Z, 0 },     /* out of high-Z */
        };
        for (size_t i = 0; i < sizeof setup / sizeof setup[0]; i++) {
            uint8_t reg = setup[i][0], val = 0;
            if (i2c_master_transmit_receive(exp2, &reg, 1, &val, 1, PWROFF_I2C_MS) != ESP_OK) continue;
            val = setup[i][1] ? (uint8_t)(val | PWROFF_BIT) : (uint8_t)(val & (uint8_t)~PWROFF_BIT);
            const uint8_t w[2] = { reg, val };
            (void)i2c_master_transmit(exp2, w, sizeof w, PWROFF_I2C_MS);
        }
        uint8_t reg = PI4IOE_REG_OUT_SET, out = 0;
        if (i2c_master_transmit_receive(exp2, &reg, 1, &out, 1, PWROFF_I2C_MS) == ESP_OK) {
            for (int i = 0; i < 10; i++) {
                const uint8_t v = (i & 1) ? (uint8_t)(out | PWROFF_BIT) : (uint8_t)(out & (uint8_t)~PWROFF_BIT);
                const uint8_t w[2] = { PI4IOE_REG_OUT_SET, v };
                (void)i2c_master_transmit(exp2, w, sizeof w, PWROFF_I2C_MS);
                vTaskDelay(pdMS_TO_TICKS(50));
            }
        }
    } else {
        ESP_LOGE(TAG, "power off: expander 0x44 not up");
    }
    esp_deep_sleep_start();
}

void app_main(void)
{
    ESP_LOGW(TAG, "=== Jinxed Writer's launcher ===");

    /* NVS first: the writer's settings, its account and the saved
     * networks. Not fatal: a writer with no settings is still a writer. */
    const esp_err_t nvs_err = nvsh_init();
    if (nvs_err != ESP_OK) ESP_LOGE(TAG, "nvsh_init: %s", esp_err_to_name(nvs_err));
    else mail_account_move();

    /* Spec section 1: the bus, and the expanders holding the panel's
     * reset line and USB5V_EN. Then the port's owner, before anything
     * registers a class with it (the card does, here; the keyboard does
     * when the writer asks). */
    ESP_ERROR_CHECK(tab5io_init());
    ESP_ERROR_CHECK(usbhost_init(tab5io_exp2()));
    static const storage_usb_t usb = {
        .register_class = usbhost_register_class,
        .set_power      = usbhost_set_power,
        .powered        = usbhost_powered,
    };
    storage_io_init();
    ESP_ERROR_CHECK(storage_init(&usb));

    /* The network stack and the saved networks (feckless's shared store,
     * moved once from the old "defeatist" list, u-jinxed-0032). Nothing
     * is powered: the writer's hooks say when the radio is wanted. */
    const feckless_net_start_t net = {
        .exp2                  = tab5io_exp2(),
        .usb_register_class    = usbhost_register_class,
        .usb_set_config_select = usbhost_set_config_select,
        .nvs_ns                = NULL,
        .migrate_from_ns       = NET_NS_OLD,
    };
    const esp_err_t net_err = feckless_net_start(&net);
    if (net_err != ESP_OK) ESP_LOGW(TAG, "network start: %s", esp_err_to_name(net_err));

    /* The box. The stack guard's interrupt out of every core's routing
     * first, which a window needs. */
    feckless_umode_guard_unroute();
    size_t box = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    box = box > HOST_KEEP ? box - HOST_KEEP : 0;
    if (box > BOX_MAX) box = BOX_MAX;
    box &= ~(size_t)63;
    static const char *const ns[] = { APP_NS };
    (void)feckless_box_calls_nvs(ns, 1);
    feckless_box_calls_write_filter(may_write);
    uint32_t n = 0;
    const feckless_umode_call_t *calls = feckless_box_calls_v1(&n);
    feckless_umode_app_t *app = NULL;
    const esp_err_t err = feckless_umode_load(elf_start, (size_t)(elf_end - elf_start), calls, n,
                                              (uint32_t)box, BOX_STACK, &app);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "the writer would not load in a box of %u KB: %s",
                 (unsigned)(box / 1024), esp_err_to_name(err));
        return;
    }
    ESP_LOGI(TAG, "the writer in a box of %u KB, %u calls", (unsigned)(box / 1024), (unsigned)n);
    const feckless_umode_end_t end = feckless_umode_app_run_on(app, BOX_CORE);
    if (end.reason == FECKLESS_UMODE_END_FAULT) {
        uint32_t va = 0;
        const bool in_elf = feckless_umode_app_elf_vaddr(app, end.pc, &va);
        ESP_LOGE(TAG, "the writer FAULTED: %s at 0x%08x (0x%08x), ELF %s0x%08x",
                 feckless_umode_cause_name(end.mcause), (unsigned)end.pc, (unsigned)end.mtval,
                 in_elf ? "" : "not in the image ", (unsigned)va);
    }
    feckless_umode_unload(app);
    /* What the writer said its end meant, taken once, before the box's
     * state goes: power.c asks for a power off, and (0063) the settings'
     * "To launcher" for the launcher whose slot this firmware is in. */
    const feckless_box_wish_t wish = feckless_box_calls_wish();
    feckless_box_calls_end();
    if (wish == FECKLESS_BOX_WISH_POWER_OFF) power_off();
    if (wish == FECKLESS_BOX_WISH_LAUNCHER) feckless_launcher_exit();   /* no return where there is one */
    /* A fault, or an end it did not mean: the text is on the card as the
     * last append left it, and the writer starts again. A fault at start
     * would loop, three seconds a turn, the reason in the log each time. */
    ESP_LOGE(TAG, "the writer ended: reason %d; restarting", (int)end.reason);
    vTaskDelay(pdMS_TO_TICKS(3000));
    esp_restart();
}
