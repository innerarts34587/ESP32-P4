// 键鼠没认到时：判断原因（经 kmlink 的 diag 告诉 S3-B 和 APP），并决定什么时候让 USB 口重新上电再认一次。
// ESP-IDF 的 USB 主机识别失败后会把口停用，等人拔插；很多用户的「插上了却侦测不到」就是停在这里（2026-12-15）。
// 纯函式，tests/test_host.c 在电脑上测。
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif

typedef struct {
    bool conn;          // USB 口上有东西（D+ 或 D- 被拉高）
    bool kbd, mouse;    // 已经能用的。键盘自带的「鼠标介面」这类还没送过资料的不算，见 iface_order.h
    bool idle;          // 这两秒没有按键也没有移动
    bool over;          // 过流（只有一体板读得到）
    uint8_t devices;    // 驱动知道的设备，包括识别失败的
    uint8_t ready;      // 其中识别完成的
    uint8_t hubs;
    uint8_t fails;      // Hub 上识别失败的次数（重新连接后归零）。Hub 的口失败后驱动会删掉设备、关掉那个口，从 devices 看不出来
    uint8_t channels;   // 用掉的 USB 通道（S3 共 8 个、P4 高速口 16 个）：每个设备 1 个、Hub 再加 1 个、每个开著的介面 1 个
} usb_seen_t;

typedef struct {
    uint32_t since, gone;
    uint8_t tries, devices, ready, have;
    uint8_t best;       // 试到现在认到过的。重新连接时东西会先消失再回来，不能当成新插的、把次数清零
    bool cut;           // 刚要求重新连接
} usb_watch_t;

#if CONFIG_IDF_TARGET_ESP32P4
#define USB_CHANNELS 16     // 高速口（HUSB）
#else
#define USB_CHANNELS 8
#endif

// 回传 true = 现在让 USB 口重新上电。*diag 填入 KMLINK_D_*
bool usb_watch(usb_watch_t *w, const usb_seen_t *s, uint32_t now, uint8_t *diag);

// 设备的配置描述符里有没有键鼠（HID）或 Hub 介面。都没有的（扩展坞的读卡器、网卡等）不用接，把 USB 通道留给键鼠
bool usb_config_useful(const uint8_t *d, size_t len);

// 把 HID 介面的输出端点（键盘灯用，这里不用）从配置描述符里拿掉：驱动占用介面时每个端点都要一个 USB 通道，
// 通道用完时整个介面就打不开。轮询间隔写成 0 的也改成 10 ms，不然驱动不接
void usb_config_trim(uint8_t *d, size_t len);
