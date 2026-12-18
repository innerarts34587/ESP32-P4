// 轮盘手势模型：使用者在 APP 采样页录的推出、转向轨迹，S3-B 每次推轮盘时从里面挑两条混合播放。
// 所有游戏共用一份（是「你的手」，不是某个游戏的设定），和键位分开存。
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define HAND_POINTS     16     // 每条轨迹等时间间隔取 16 点（起点 (0,0) 不存）
#define HAND_MAX        32
#define HAND_HEADER     16
#define HAND_STROKE_LEN 35
#define HAND_MAX_LEN    (HAND_HEADER + HAND_MAX * HAND_STROKE_LEN)

enum { HAND_PUSH = 0, HAND_TURN = 1 };

// along：沿起点→终点方向走了多少（终点 = 1）；side：侧向偏离（相对行程长度）。
// 推出的 side 以行程方向转 +90°（画面座标 y 朝下）为正；转向的 side 以「远离轮盘中心」为正。
typedef struct {
    uint8_t type;
    uint16_t ms;                   // 这条轨迹花的时间
    float dist;                    // 录的时候的行程长度（轮盘半径为 1）
    float along[HAND_POINTS], side[HAND_POINTS];
} hand_stroke_t;

typedef struct {
    uint32_t id;                   // APP 产生，用来确认板上的是不是同一份
    uint8_t n, n_push, n_turn;     // n = 0：没有模型，轮盘照旧
    float drift_r;                 // 按住时手指自然漂移的半径（轮盘半径为 1），0 = 不动
    uint16_t drift_ms;             // 漂移一段的平均时间
    float push_scale, turn_scale;  // 播放时的时间倍率：APP 设定的推出／转向时间 ÷ 录到的中位数（1 = 照录的速度）
    hand_stroke_t s[HAND_MAX];     // 推出在前、转向在后
} hand_t;

// 格式：[0]'H' [1]'D' [2]版本 2 [3]条数 n [4..7]id [8..9]drift_r（万分之一半径） [10..11]drift_ms
//   [12..13]推出时间 ms [14..15]转向时间 ms（播放时把录到的中位数换成这个，保留每条之间的快慢差别；0 = 照录的速度）
//   之后每条 35 byte：[0]类型 [1]时间（×4 ms） [2]行程（百分之一半径） [3..18]along（÷200） [19..34]side（有号，÷400）
// 推出的行程 > 1 表示推到圈外（真人推轮盘常推出圈外），播放时照这个距离推。
// 不合法时回传 false，out 不变。n = 0 表示清除模型。
bool hand_parse(const uint8_t *d, size_t len, hand_t *out);
