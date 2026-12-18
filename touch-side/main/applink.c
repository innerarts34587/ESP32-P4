#include "applink.h"
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "profile.h"
#include "hand.h"
#include "tinyusb.h"
#include "version.h"

static QueueHandle_t key_events;
static volatile uint8_t cursor_ms = 4;          // 送出游标位置的间隔，预设 120 帧 × 2

void app_cursor_rate(uint8_t fps)
{
    if (fps < 30) fps = 30;
    if (fps > 240) fps = 240;
    uint8_t ms = 500 / fps;                      // 画面每帧至少收到两次新位置
    cursor_ms = ms < 2 ? 2 : ms;
}

// 上一帧送到一半 APP 就没在读了，还欠的部分。要先补完才能送下一帧，否则 APP 会把后面的帧当成这一帧的内容，
// 一直凑不齐，以为板子没回应。只有 app_task 会用到
#define FRAME_MAX (5 + PROFILE_MAX_LEN)         // 最长的回复是键位
static uint8_t tx[FRAME_MAX];
static uint16_t tx_len, tx_off;

// 送出 tx 剩下的部分，最多等 200 ms；送完回传 true
static bool push_tx(void)
{
    TickType_t start = xTaskGetTickCount();
    while (tx_off < tx_len) {
        uint32_t n = tud_vendor_write(tx + tx_off, tx_len - tx_off);
        tx_off += n;
        if (n) continue;
        tud_vendor_write_flush();
        if (!tud_mounted()) tx_len = tx_off = 0;                                // 重新插线后从头开始
        if (!tx_len || xTaskGetTickCount() - start > pdMS_TO_TICKS(200)) {      // APP 没在读
            if (!tx_off) tx_len = 0;                                            // 一个 byte 都没送：整帧不要了
            return false;
        }
        vTaskDelay(1);
    }
    tx_len = tx_off = 0;
    tud_vendor_write_flush();
    return true;
}

static void send_frame(uint8_t cmd, const uint8_t *data, uint16_t len)
{
    if (5 + len > FRAME_MAX || !push_tx()) return;
    const uint8_t head[5] = {0xAB, 0xCD, cmd, len & 0xFF, len >> 8};
    memcpy(tx, head, sizeof head);
    memcpy(tx + sizeof head, data, len);
    tx_len = sizeof head + len;
    push_tx();
}

static TickType_t edit_heard;                   // 最后一次收到「保持编辑」
static bool edit_on;                            // APP 正在编辑

static void handle(uint8_t cmd, const uint8_t *d, uint16_t len)
{
    static uint8_t buf[PROFILE_MAX_LEN];
    switch (cmd) {
    case APP_CURSOR_ENABLE:
        if (len == 1) app_cursor_enable(d[0] != 0);
        break;
    case APP_CURSOR_RATE:
        if (len == 1) app_cursor_rate(d[0]);
        break;
    case APP_SET_PROFILE: {
        uint8_t ok = app_on_set_profile(EDIT_APP, d, len);
        send_frame(0x81, &ok, 1);
        break;
    }
    case APP_GET_PROFILE:
        send_frame(0x82, buf, app_on_get_profile(buf, sizeof buf));
        break;
    case APP_SET_HAND: {
        uint8_t ok = app_on_set_hand(EDIT_APP, d, len);
        send_frame(0x88, &ok, 1);
        break;
    }
    case APP_GET_HAND: {
        uint8_t r[5];
        app_hand_info(r);
        send_frame(0x89, r, sizeof r);
        break;
    }
    case APP_SET_EDIT:
        if (len != 1) break;
        app_on_edit(EDIT_APP, d[0]);
        edit_on = d[0];
        edit_heard = xTaskGetTickCount();
        break;
    case APP_PING: {
        uint8_t r[9] = {APP_PROTOCOL_VERSION, app_on_flags()};
        app_profile_rev(r + 2);
        for (int i = 0; i < 4; i++) r[4 + i] = (uint32_t)FW_BUILD >> 8 * i;
        r[8] = app_on_diag();
        send_frame(0x84, r, sizeof r);
        break;
    }
    case APP_SET_ROTATION:
        if (len == 1 && d[0] <= 3) app_on_rotation(d[0]);
        break;
    case APP_SET_PANEL:
        app_on_panel(d, len);
        break;
    case APP_PROBE:
        app_on_probe(d, len);
        break;
    }
}

static void app_task(void *arg)
{
    enum { RX_MAX = PROFILE_MAX_LEN > HAND_MAX_LEN ? PROFILE_MAX_LEN : HAND_MAX_LEN };
    static uint8_t rx[5 + RX_MAX];
    uint16_t n = 0;
    TickType_t last_rx = 0, sampled = 0, sent = 0;
    uint8_t prev[5] = {0};
    while (true) {
        uint8_t ev[2];
        while (xQueueReceive(key_events, ev, 0)) if (tud_mounted()) send_frame(APP_KEY_EVENT, ev, 2);

        TickType_t now = xTaskGetTickCount();
        // 只送最新位置，避免 USB 壅塞时排队播放过期轨迹。
        if (now - sampled >= pdMS_TO_TICKS(cursor_ms)) {
            sampled = now;
            uint8_t cur[5];
            app_cursor_state(cur);
            if (tud_mounted() && (cur[0] || prev[0]) &&
                (memcmp(cur, prev, sizeof cur) || now - sent >= pdMS_TO_TICKS(250))) {
                send_frame(APP_CURSOR, cur, sizeof cur);
                memcpy(prev, cur, sizeof cur);
                sent = now;
            }
        }
        // APP 编辑中每 0.5 秒送一次「保持编辑」，3 秒没收到就恢复游戏（APP 关掉、当掉，或 2.6.2 以前收起动画时漏送结束）。
        // 只看这个心跳，不看其他指令：APP 平常一直在送旋转、游标心跳，看全部指令的话永远不会逾时
        if (edit_on && now - edit_heard > pdMS_TO_TICKS(3000)) { edit_on = false; app_on_edit(EDIT_APP, false); }
        if (tx_len && !tud_mounted()) tx_len = tx_off = 0;                   // 拔线了，欠的不用补
        if (n && now - last_rx > pdMS_TO_TICKS(200)) n = 0;                  // 丢弃不完整的帧

        uint8_t b;
        if (!tud_vendor_available()) { vTaskDelay(1); continue; }
        while (tud_vendor_available() && tud_vendor_read(&b, 1) == 1) {
            last_rx = now;
            if ((n == 0 && b != 0xAB) || (n == 1 && b != 0xCD)) { n = b == 0xAB; rx[0] = b; continue; }
            rx[n++] = b;
            if (n < 5) continue;
            uint16_t len = rx[3] | rx[4] << 8;
            if (len > RX_MAX) { n = 0; continue; }
            if (n < 5 + len) continue;
            handle(rx[2], rx + 5, len);
            n = 0;
        }
    }
}

void applink_start(void)
{
    key_events = xQueueCreate(32, 2);
    assert(key_events);
    xTaskCreatePinnedToCore(app_task, "app", 4096, NULL, 4, NULL, 0);
}

void applink_key_event(uint8_t code, bool down)
{
    if (!key_events) return;                // 没有 APP 通道（P4 调键位模式）
    const uint8_t ev[2] = {code, down};
    xQueueSend(key_events, ev, 0);
}
