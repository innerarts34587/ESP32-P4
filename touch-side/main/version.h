// 固件版本：年月日＋当天第几版（2 位）。每次要发布的固件都要加大；S3-B 和 P4 用同一个档案、各自编译。
// 经 USB（PING 回复，给 APP）和 COM 口（#KM 状态行，给 Windows 程式）回报，两边用它判断要不要更新。
// 固件档里留一个 "KMFW=版本" 的字串，tools/app_release.py 从固件库的档案读出来写进 update.json。
#pragma once
// 这份固件至少要哪一版 APP（versionCode）才认得，比它旧的 APP 会找不到板子。不写进固件，只给 app_release.py 用。0 = 都可以
#define FW_APP_MIN 53  // P4 轮换配对与产品名需要 HYA 3.0.2
#define FW_BUILD 2026121806
#define FW_STR_(x) #x
#define FW_STR(x) FW_STR_(x)
#define FW_TAG "KMFW=" FW_STR(FW_BUILD)
