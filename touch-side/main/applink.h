// 与手机 APP 的通讯（USB 厂商介面）。帧：AB CD 命令 长度(2，小端) 内容
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum {
    APP_SET_PROFILE = 0x01,    // 内容 = profile 二进位；回复 81 [1=成功 0=格式错误 2=已套用但存档失败]
    APP_GET_PROFILE = 0x02,    // 回复 82 [profile 二进位，可能为空]
    APP_SET_EDIT    = 0x03,    // [0/1] 编辑模式：停止触控，并回报按键
    APP_PING        = 0x04,    // 回复 84 [协议版本, 旗标, 键位版本, 最后写入者, 固件版本（4 byte 小端，见 version.h；2026-12-14 第 2 版起）, 没侦测到键鼠的原因（kmlink.h 的 KMLINK_D_*，S3-B 2026121509、P4 2026121601 起）]；编辑模式需每秒 ping，否则 3 秒后自动退出
                               // 键位版本每次写入加一（开机时随机），变了就重新 GET_PROFILE；写入者 1 = APP，2 = 网页，0 = 不知道
    APP_SET_ROTATION = 0x05,   // [0..3] 萤幕方向改变时由 APP 通知
    APP_CURSOR_ENABLE = 0x06, // 悬浮窗每秒续期，0 关闭
    APP_CURSOR_RATE = 0x07,   // [每秒帧数 30..240] 游标的画面更新率，板子以两倍频率送出位置
    APP_SET_HAND    = 0x08,    // 内容 = 轮盘手势模型（格式见 common/mapper/hand.h，n = 0 清除）；回复 88 [1=成功 0=格式错误 2=已套用但存档失败]
    APP_GET_HAND    = 0x09,    // 回复 89 [id（4 byte 小端）, 条数]；没有模型时 id 0、条数 0
    APP_SET_PANEL   = 0x0A,    // 取代 SET_ROTATION：手机接外接显示器时的座标换算 [方向, x, y, w, h]，见 common/mapper/mapper.h 的 panel_map_t；之后收到 SET_ROTATION 就恢复整面
    APP_PROBE       = 0x0B,    // 内容 = 1..4 个点 [x, y]（各 uint16 小端，触控萤幕的原始座标 0..65535）。放开所有手指，依序各点一下，APP 由实际落点算出换算方式
    APP_CURSOR = 0x91,        // flags (显示、按下), x/y 各 16 位小端，游戏方向
    APP_KEY_EVENT   = 0x90,    // S3-B -> APP：[代码, 1=按下 0=松开]
};
#define APP_PROTOCOL_VERSION 3   // 2：有 SET_HAND／GET_HAND（2026-12-12）；3：有 SET_PANEL／PROBE（2026-12-14）
// PING 回复的旗标：bit0 S3-A 连线 bit1 键盘 bit2 鼠标 bit3 编辑模式 bit4 游戏模式 bit5 有键位

// 编辑模式的来源：APP 和网页各自计时，任一个在编辑就停止触控
enum { EDIT_APP = 1, EDIT_WEB = 2 };

// 由 main.c 实作
uint8_t app_on_set_profile(uint8_t source, const uint8_t *data, uint16_t len);   // source = EDIT_APP 或 EDIT_WEB
void app_profile_rev(uint8_t out[2]);                                               // [键位版本, 最后写入者]
uint16_t app_on_get_profile(uint8_t *out, uint16_t max);
uint8_t app_on_set_hand(uint8_t source, const uint8_t *data, uint16_t len);          // source = EDIT_APP 或 EDIT_WEB
uint16_t app_on_get_hand(uint8_t *buf, uint16_t max);                                // 给网页读回；0 = 没有轨迹
void app_hand_info(uint8_t out[5]);                                                 // [id（4 byte）, 条数]
void app_on_edit(uint8_t source, bool on);
void app_on_rotation(uint8_t rotation);
void app_on_panel(const uint8_t *data, uint16_t len);
void app_on_probe(const uint8_t *data, uint16_t len);
uint8_t app_on_flags(void);
uint8_t app_on_diag(void);                                                          // 没侦测到键鼠的原因，kmlink.h 的 KMLINK_D_*

void app_cursor_enable(bool on);
void app_cursor_rate(uint8_t fps);
void app_cursor_state(uint8_t out[5]);
void app_get_dummy(uint16_t *x, uint16_t *y);                                     // iOS 垫底手指位置（游戏画面比例 0..65535）
bool app_set_dummy(uint16_t x, uint16_t y);
uint8_t app_get_retap(void);                                                       // iOS 三指防卡视角抬手档位（0/12/18/28/45 ms，预设 18）
bool app_set_retap(uint8_t ms);
unsigned app_usb_options(void);
bool app_set_usb_option(unsigned option, bool on);
bool app_set_ios(bool on);                                                         // 存输出模式（0 Android、1 iOS），重新开机后生效
void app_request_mode(bool ios);                                                   // Windows 程式或 APP 要求换模式：主回圈存档后重新开机（模式相同就不动）
// USB 厂商控制请求（两种模式都收，iOS 模式也能用）：bmRequestType 0x40、bRequest = USB_REQ_SET_MODE、wValue 0 = Android、1 = iOS。
// Android APP 侦测到 iOS 模式的板子（PID 0x4015）就送这个，把板子切回 Android
#define USB_REQ_SET_MODE 0x4D
// 同样的厂商请求，bRequest = USB_REQ_DOWNLOAD、wValue 0：板子重新开机进 ROM 下载模式，USB 口变成 USB-Serial-JTAG（303A:1001），
// 手机 APP 直接用同一条线烧录。烧完由 APP 用看门狗重新开机（P4 从 2026121601 起支援，更旧的收到后不会动）
#define USB_REQ_DOWNLOAD 0x44
void app_request_download(void);
void app_diag(uint32_t out[6]);                                                    // 断线、S3-A 重开机、悬浮窗心跳中断次数、最长断线 ms、CRC 错误、S3-A USB 传输错误
void applink_start(void);
void applink_key_event(uint8_t code, bool down);    // 可从其他任务呼叫
