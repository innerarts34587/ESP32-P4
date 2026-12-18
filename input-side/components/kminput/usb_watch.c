#include "usb_watch.h"
#include "kmlink.h"

#define GONE_MS   1500      // 这么久没有东西才算真的没插（重新上电时会短暂没有）
#define FIRST_MS  4000      // 设备数没有变化这么久还没认到，就重试。Hub 一层层认约 2–3 秒
#define LATER_MS  10000
#define SLOW_MS   30000
#define PART_MAX  2         // 键盘、鼠标已经有一个能用时，重试会让它断一下，所以只试这么多次；第二次要等闲著
#define BLIND_MAX 3         // 没有识别失败、只是没看到键鼠（空的 Hub、别的设备）时试这么多次就好，不然灯会一直闪

bool usb_watch(usb_watch_t *w, const usb_seen_t *s, uint32_t now, uint8_t *diag)
{
    const uint8_t have = s->kbd | s->mouse << 1;
    // 只有认到以前没认到的、或用户自己拔了东西，才重新计次数。以前一有变化就清零，而重新连接本身就会让键盘消失再回来，
    // 结果一个设备一直识别失败时，正常的键盘每 6 秒被断开一次，没有上限（2026-12-17）
    if (!w->cut && s->ready < w->ready) { w->tries = 0; w->best = have; }
    if (have & ~w->best) { w->tries = 0; w->best |= have; }
    w->cut = false;
    w->ready = s->ready;
    if (have != w->have) { w->have = have; w->since = now; }
    if (s->devices != w->devices) { w->devices = s->devices; w->since = now; }      // 还在一个个认，不要打断
    if (s->conn) w->gone = now;

    const bool full = s->channels >= USB_CHANNELS, failed = s->devices > s->ready || s->fails;
    if (have == 3) { *diag = KMLINK_D_OK; return false; }
    if (s->over) { *diag = KMLINK_D_OVERCURRENT; w->since = now; return false; }    // 限流开关自己会恢复

    if (have) {
        *diag = full ? KMLINK_D_FULL : failed ? KMLINK_D_FAILED : KMLINK_D_OK;
        if (!failed || (w->tries && !s->idle) || w->tries >= PART_MAX || now - w->since < FIRST_MS) return false;
    } else {
        if (!s->conn) {
            w->since = now;
            if (now - w->gone < GONE_MS) { *diag = KMLINK_D_TRYING; return false; }
            w->tries = w->best = 0;
            *diag = KMLINK_D_NONE;
            return false;
        }
        *diag = !w->tries || (w->best && now - w->since < FIRST_MS) ? KMLINK_D_TRYING : full ? KMLINK_D_FULL : failed || !s->devices ? KMLINK_D_FAILED
              : s->ready == s->hubs ? KMLINK_D_HUB_ONLY : KMLINK_D_NOT_HID;
        if (s->devices && !failed && !full && w->tries >= BLIND_MAX) return false;
        if (now - w->since < (w->tries < 3 ? FIRST_MS : w->tries < 8 ? LATER_MS : SLOW_MS)) return false;
    }
    w->since = now;
    w->cut = true;
    if (w->tries < 255) w->tries++;
    return true;
}

bool usb_config_useful(const uint8_t *d, size_t len)
{
    for (size_t i = 0; i + 2 <= len && d[i] >= 2; i += d[i])
        if (d[i + 1] == 4 && d[i] >= 9 && i + 9 <= len && (d[i + 5] == 3 || d[i + 5] == 9)) return true;   // 介面描述符：3 = HID，9 = Hub
    return false;
}

void usb_config_trim(uint8_t *d, size_t len)
{
    uint8_t *hid = NULL;
    for (size_t i = 0; i + 2 <= len && d[i] >= 2 && i + d[i] <= len; i += d[i]) {
        if (d[i + 1] == 4 && d[i] >= 9) hid = d[i + 5] == 3 ? d + i : NULL;
        if (!hid || d[i + 1] != 5 || d[i] < 7) continue;
        if (!(d[i + 2] & 0x80)) { d[i + 1] = 0xFF; hid[4]--; }          // 换成没人认得的描述符类型，长度不变
        else if (!d[i + 6]) d[i + 6] = 10;
    }
}
