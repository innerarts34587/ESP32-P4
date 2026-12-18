// USB 复合装置。Android 模式：介面 0 触控屏、介面 1 给 APP 用的数据通道。
// iOS 模式：只有介面 0「相对滑鼠 + 触控板」（手机要打开辅助使用的缩放），见 usb.c。
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "mapper.h"

uint16_t usb_vid(void);
uint16_t usb_pid(void);
const char *usb_product(void);
const char *usb_maker(void);
const char *usb_interface_name(void);
uint16_t usb_device_revision(void);
void usb_init(bool ios, unsigned options);        // 开机时决定一次，改了要重新开机。fresh：序号每次插电换一个（见 usbid.h）
const char *usb_fresh_serial(void);     // 这次用的序号；固定模式是 NULL
void usb_net_mode(bool ios);                // 代替 usb_init：不当触控装置，只记住输出模式（P4 调键位时 USB 是网卡）。网页换模式时再呼叫一次
bool usb_ios(void);
void usb_disconnect(void);                  // 重新开机前先让手机知道板子拔掉了
void usb_pad_dump(void);                    // iOS 诊断：印出手指按放纪录（#PAD 行）
void usb_set_dummy(float x, float y);       // iOS 垫底手指位置（手机直放座标 0..1）
void usb_set_dummy_pair(float x0, float y0, float x1, float y1, bool look_relay);
bool usb_ios_dummies_ready(uint32_t now_ms, uint32_t min_age_ms); // 主垫底已在手机按下且满指定毫秒
uint32_t usb_ios_dummy_wait(uint32_t now_ms, uint32_t min_age_ms); // 距离垫底落定满 min_age_ms 还差几毫秒（0 = 已就绪）
bool usb_ios_lift_settled(bool look_relay); // iOS 视角指抬起与垫底落定是否皆已送达手机
bool usb_ios_look_reported(bool look_relay); // iOS 目前是否已有视角指按下状态送达手机
uint32_t usb_ios_pad_seq(void);             // iOS 触控板报告成功送出序号
// 送出目前触点（座标已转成手机直屏方向）。没有变化时不送；USB 忙时回传 false，下次再试。
bool usb_send_touch(const touch_t panel[MAPPER_SLOTS], uint32_t now_ms, uint8_t min_ms);
bool usb_send_mouse(uint8_t buttons, int32_t dx, int32_t dy);      // 只有 iOS 模式会送（相对滑鼠）
// iOS 游戏游标（方案 B：板端计算座标，经绝对滑鼠送出，支援自订呼出位置与线性游标灵敏度）
bool usb_send_ios_cursor(bool active, uint32_t seq, uint8_t buttons, float x, float y, uint32_t now_ms);
uint32_t usb_touch_reports(void);
bool usb_mounted(void);                     // 手机已经把板子当成 USB 装置接上
void usb_touch_stats(uint32_t *busy, uint32_t *max_gap, uint32_t *downs);
