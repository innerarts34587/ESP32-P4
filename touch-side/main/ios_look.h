// iOS／iPadOS 多指防卡视角无感调度（大鸟映射同思路「视角自动抬手重落」＋ 配合 usb.c 双垫底提前落定锁住）：
// 1. 原因：iPadOS 18 +《和平精英》开启辅助使用「缩放」时，若视角指已在滑动中才新落下第 3 指与空白处垫底指，
//    游戏会把后落下的静止触点当成新的视角控制指，导致滑鼠怎么滑视角都不动。
// 2. 五档可调（预设 18 ms，可于板端网页切换：0 关闭／12 ms／18 ms／28 ms／45 ms）：
//    a) 0（关闭）：不抬起视角指（仅保留 usb.c 双垫底凑 4 指避开缩放三指手势），适合《三角洲行动》或 iPhone 等不抢视角的环境。
//    b) 12 / 18 / 28 / 45 ms：当非视角按键数由 <2 增至 >=2 且视角指已在手机按住时，立即抬起视角指（连同 8ms USB 节流未送微位移一并保留于 carry_x/y），
//       待 USB 确认垫底落定且满指定毫秒后，让视角指往移动反侧偏置单独重落（留出 ~85% 行程），重落送达后仅等 4 ms 并在 12 ms 内线性补完位移。
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "mapper.h"

#define IOS_LOOK_RETAP_DEFAULT 18   // 预设档位：18ms（略多于 60Hz 一帧 16.7ms）
#define IOS_LOOK_SETTLE_MS      4   // 重落起点送达 USB 后到开始移动的间隔（跳过单指稳定的 18ms 按下停顿）
#define IOS_LOOK_CATCHUP_STEPS 12   // 分 12ms（跨两份 8ms USB 报告）线性补完抬手期间位移，不瞬移

typedef struct {
    uint32_t settled_ms;
    uint32_t prev_pad_seq;
    float sent_px, sent_py;
    float step_px, step_py;
    uint16_t gap_ms;
    uint8_t prev_keys;
    uint8_t sent_slot, step_slot;
    bool lifting;
    bool settled;
    bool fast_settle;
    bool has_sent, step_down;
} ios_look_t;

static inline bool ios_look_retap_valid(uint8_t ms)
{
    return ms == 0 || ms == 12 || ms == 18 || ms == 28 || ms == 45;
}

static inline uint32_t ios_look_lead_for(uint8_t retap_ms)
{
    return retap_ms == 0 ? 0 : (retap_ms < 18 ? 8 : 12);
}

static inline bool ios_look_playing(const mapper_t *m)
{
    return m->game_mode && !m->cursor_active && !m->menu_active && !m->cursor_gap;
}

static inline uint8_t ios_non_look_count(const mapper_t *m, const profile_t *p)
{
    int first_btn = 2 + (p->look_mode == LOOK_RELAY);
    int limit = m->slot_limit && m->slot_limit < MAPPER_SLOTS ? m->slot_limit : MAPPER_SLOTS;
    uint8_t n = m->touch[0].down ? 1 : 0;
    for (int i = first_btn; i < limit; i++) n += m->touch[i].down ? 1 : 0;
    return n;
}

static inline bool ios_any_look_down(const mapper_t *m, const profile_t *p)
{
    return m->touch[1].down || (p->look_mode == LOOK_RELAY && m->touch[2].down);
}

static inline void ios_lift_look_slots(mapper_t *m, const profile_t *p, uint32_t now)
{
    m->touch[1].down = false;
    if (p->look_mode == LOOK_RELAY) m->touch[2].down = false;
    m->relay = false;
    m->look_lifting = true;
    m->look_lift_ms = now;
}

// 取代直接呼叫 mapper_step（仅在 usb_ios() 为真时呼叫；Android 仍直接走原生 mapper_step）
static inline void ios_look_step(ios_look_t *s, mapper_t *m, const profile_t *p,
                                 const kmlink_state_t *in, uint32_t now,
                                 uint8_t retap_ms, bool lift_settled,
                                 uint32_t dummy_wait_ms, bool look_reported, uint32_t pad_seq)
{
    if (retap_ms == 0) {
        if (s->lifting) {
            m->look_lifting = false;
            if (m->bag_look == 3) m->bag_look = 0;
            m->look_rejoin = true;
        }
        *s = (ios_look_t){.prev_pad_seq = pad_seq};
        mapper_step(m, p, in, now);
        return;
    }

    if (pad_seq != s->prev_pad_seq) {
        s->prev_pad_seq = pad_seq;
        s->has_sent = s->step_down;
        s->sent_slot = s->step_slot;
        s->sent_px = s->step_px;
        s->sent_py = s->step_py;
    }

    if (s->lifting) {
        if (!m->look_lifting || !ios_look_playing(m)) {
            s->lifting = false;
            s->settled = false;
        } else {
            if (!s->settled && lift_settled) {
                s->settled = true;
                s->settled_ms = now;
            }
            if (s->settled && (uint32_t)(now - s->settled_ms) >= s->gap_ms) {
                s->lifting = false;
                s->settled = false;
                s->fast_settle = true;
                m->look_lifting = false;
                if (m->bag_look == 3) m->bag_look = 0;
                m->look_rejoin = true;          // 往移动反侧偏置起点，留出 ~85% 视角框行程
            } else {
                m->look_lift_ms = now;          // 持续延长抬起计时，期间滑鼠位移完整累加于 carry_x/y
            }
        }
    }

    if (s->fast_settle) {
        if (!ios_look_playing(m)) {
            s->fast_settle = false;
        } else if (ios_any_look_down(m, p) && look_reported &&
                   (uint32_t)(now - m->look_press_ms) >= IOS_LOOK_SETTLE_MS) {
            if ((uint32_t)(now - m->look_press_ms) < 18) m->look_press_ms = now - 18;
            m->catchup_steps = IOS_LOOK_CATCHUP_STEPS;
            s->fast_settle = false;
        }
    }

    bool was_look_down = ios_any_look_down(m, p);
    bool valid_delta = m->has_base && m->session == in->session;
    float saved_cx = m->carry_x;
    float saved_cy = m->carry_y;
    if (was_look_down && !m->look_lifting && s->has_sent && s->sent_slot == m->look_slot) {
        saved_cx += m->look_px - s->sent_px;
        saved_cy += m->look_py - s->sent_py;
    }
    if (valid_delta) {
        saved_cx += (int16_t)(in->x - m->base_x) * (p->sens_x / 256.0f);
        saved_cy += (int16_t)(in->y - m->base_y) * (p->sens_y / 256.0f);
    }

    mapper_step(m, p, in, now);

    if (!ios_look_playing(m)) {
        uint32_t seq = s->prev_pad_seq;
        *s = (ios_look_t){.prev_pad_seq = seq};
        return;
    }

    uint8_t keys = ios_non_look_count(m, p);

    if (s->lifting && keys < 2) {
        s->lifting = false;
        s->settled = false;
        s->fast_settle = true;
        m->look_lifting = false;
        if (m->bag_look == 3) m->bag_look = 0;
        m->look_rejoin = true;
    }

    uint32_t lead_ms = ios_look_lead_for(retap_ms);
    if (!s->lifting && keys >= 2 && ios_any_look_down(m, p) && (s->prev_keys < 2 || dummy_wait_ms > 0)) {
        uint16_t wait = (was_look_down || look_reported)
                        ? retap_ms
                        : (uint16_t)(dummy_wait_ms ? dummy_wait_ms : lead_ms);
        ios_lift_look_slots(m, p, now);
        m->carry_x = saved_cx;
        m->carry_y = saved_cy;
        s->lifting = true;
        s->settled = false;
        s->fast_settle = false;
        s->has_sent = false;
        s->gap_ms = wait;
    }

    s->prev_keys = keys;
    s->step_down = m->touch[m->look_slot].down;
    s->step_slot = m->look_slot;
    s->step_px = m->look_px;
    s->step_py = m->look_py;
}
