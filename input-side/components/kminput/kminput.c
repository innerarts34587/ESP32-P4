// USB Host 读取键鼠（可经 Hub），整理成 kmlink_state_t；S3-A 和 P4 单板共用。
// 骨架来自 ESP-IDF 官方范例 examples/peripherals/usb/host/hid（Unlicense / CC0-1.0）。
#include "kminput.h"
#include <inttypes.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_system.h"
#include "soc/usb_dwc_struct.h"
#include "usb/hid_host.h"
#include "usb/hid_usage_keyboard.h"
#include "usb/usb_host.h"
#include "hid_iface.h"
#include "iface_order.h"
#include "usb_watch.h"

static const char *TAG = "input";

#if CONFIG_IDF_TARGET_ESP32P4
#define DWC USB_DWC_HS           // P4 用高速口（HUSB）读键鼠
#else
#define DWC USB_DWC
#endif
#define MAX_IFACES  6            // 最多同时开几个介面；真正的上限是 USB 通道

typedef struct {
    hid_host_device_handle_t handle;   // NULL = 空位
    uint8_t addr;                      // USB 地址：分辨是不是同一个设备的介面
    bool boot;                         // 标准的 Boot 键盘或鼠标；false = 靠报告描述符认出来的
    bool sure;                         // 设备的主介面；false = 附带的，可能是从不送资料的假键盘、假鼠标
    bool started;
    bool kbd, mouse;                   // 能用的是哪一种（一个介面可能两种都有）
    bool seen_kbd, seen_mouse;         // 真的送过按键、移动
    hid_iface_t io;                    // 报告怎么读，见 hid_iface.h
    uint8_t mods, keys[6], buttons;
} iface_t;

typedef struct {
    enum { EV_CONNECTED, EV_RECOVER } type;
    hid_host_device_handle_t handle;
} event_t;

static uint32_t now_ms(void) { return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS); }

static QueueHandle_t events;
static void (*changed)(void);
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;   // 保护以下状态
static iface_t ifaces[MAX_IFACES];
static uint16_t acc_x, acc_y, acc_wheel;
static uint32_t mouse_reports;
static uint8_t usb_diag = KMLINK_D_TRYING;   // 现在认到什么程度，经 diag 送出去
static uint8_t transfer_errors;              // 诊断：USB 传输错误次数，经 flags 高 6 位送给 S3-B

// ---------------------------------------------------------------- HID 报告

// 诊断（2026-12-09 iOS 测试：按住两键时手指一起放开又按下）：键盘原始报告有变化、或 USB 传输出错时，
// 从 COM 口印一行。内容只有按键码。查完把 KBD_TRACE 改成 0。
#define KBD_TRACE 0
#if KBD_TRACE
static uint8_t trace_last[MAX_IFACES][8];
static uint32_t trace_same[MAX_IFACES];
#endif

static void on_input(iface_t *f, const uint8_t *d, size_t len)
{
#if KBD_TRACE
    const int fi = f - ifaces;
    if (f->kbd && len >= 8 && memcmp(trace_last[fi], d, 8)) {
        ESP_LOGI(TAG, "RAW 介面%d len=%u 重复%" PRIu32 " | %02X %02X | %02X %02X %02X %02X %02X %02X", fi, (unsigned)len,
                 trace_same[fi], d[0], d[1], d[2], d[3], d[4], d[5], d[6], d[7]);
        memcpy(trace_last[fi], d, 8);
        trace_same[fi] = 0;
    } else if (f->kbd && len >= 8) trace_same[fi]++;
#endif
    portENTER_CRITICAL(&lock);
    hid_state_t s = {.mods = f->mods, .buttons = f->buttons};
    memcpy(s.keys, f->keys, 6);
    if (hid_iface_input(&f->io, d, len, &s)) {
        f->buttons = s.buttons;
        acc_x += s.dx;
        acc_y += s.dy;
        acc_wheel += s.wheel;
        mouse_reports++;
        if (s.dx || s.dy || s.wheel || s.buttons) f->seen_mouse = true;
    }
    if (s.mods) f->seen_kbd = true;
    for (int k = 0; k < 6; k++) if (s.keys[k]) f->seen_kbd = true;
    f->mods = s.mods;
    memcpy(f->keys, s.keys, 6);
    portEXIT_CRITICAL(&lock);
}

static volatile bool room;                                // 有介面拔掉了，没通道可开的可以再试

static void free_iface(iface_t *f)
{
    portENTER_CRITICAL(&lock);
    *f = (iface_t){0};
    portEXIT_CRITICAL(&lock);
}

static void release_keys(iface_t *f)
{
    portENTER_CRITICAL(&lock);
    f->mods = f->buttons = 0;
    memset(f->keys, 0, sizeof f->keys);
    portEXIT_CRITICAL(&lock);
}

// 在 HID 驱动的任务里执行，不能在这里发 USB 控制请求
static void interface_cb(hid_host_device_handle_t h, const hid_host_interface_event_t event, void *arg)
{
    iface_t *f = arg;
    switch (event) {
    case HID_HOST_INTERFACE_EVENT_INPUT_REPORT: {
        uint8_t data[64];
        size_t len = 0;
        if (hid_host_device_get_raw_input_report_data(h, data, sizeof data, &len) != ESP_OK) return;
        on_input(f, data, len);
        break;
    }
    case HID_HOST_INTERFACE_EVENT_TRANSFER_ERROR: {
        // 先当成全部放开（避免卡键）；键盘设了 SET_IDLE 会定时重送目前状态，按著的键约 100 ms 内自己回来
#if KBD_TRACE
        ESP_LOGW(TAG, "ERR 介面%d 传输错误，先全部放开", (int)(f - ifaces));
        memset(trace_last[f - ifaces], 0, 8);
#endif
        release_keys(f);
        portENTER_CRITICAL(&lock);
        transfer_errors++;
        portEXIT_CRITICAL(&lock);
        const event_t ev = {EV_RECOVER, h};
        xQueueSend(events, &ev, 0);
        break;
    }
    case HID_HOST_INTERFACE_EVENT_DISCONNECTED:
        if (f->kbd || f->mouse) ESP_LOGI(TAG, "%s已拔出", f->kbd ? "键盘" : "鼠标");
        hid_host_device_close(h);
        free_iface(f);
        room = true;
        break;
    default:
        return;
    }
    if (changed) changed();
}

// ---------------------------------------------------------------- 设备连接

static void set_protocol(hid_host_device_handle_t h, bool boot)
{
    if (hid_class_request_set_protocol(h, boot ? HID_REPORT_PROTOCOL_BOOT : HID_REPORT_PROTOCOL_REPORT) != ESP_OK && boot)
        ESP_LOGW(TAG, "不接受 Boot 协议，改照描述符读");
}

static void setup_keyboard(hid_host_device_handle_t h, iface_t *f)
{
    size_t len = 0;
    const uint8_t *desc = hid_host_get_report_descriptor(h, &len);
    hid_iface_t io;
    const bool boot = hid_iface_boot_keyboard(&io, desc, len);
    f->io = io;
    set_protocol(h, boot);
    if (!boot) ESP_LOGI(TAG, "键盘照描述符读（带 Report ID%s）", io.mouse ? "，同一个介面也有鼠标" : "");
    // 每 100 ms（25 × 4 ms）重送一次目前状态，不只在按键改变时才送：传输出错被清掉的按键会自己恢复，
    // 不用放开重按。不支援的键盘会回错误，那就维持只在改变时送。
    if (hid_class_request_set_idle(h, 25, 0) != ESP_OK) hid_class_request_set_idle(h, 0, 0);
}

static void setup_mouse(hid_host_device_handle_t h, iface_t *f)
{
    size_t len = 0;
    const uint8_t *desc = hid_host_get_report_descriptor(h, &len);
    hid_iface_t io;
    const bool boot = hid_iface_boot_mouse(&io, desc, len);
    f->io = io;
    set_protocol(h, boot);
    if (boot) ESP_LOGW(TAG, "看不懂鼠标描述符，改用 Boot 格式（侧键不可用）");
    else ESP_LOGI(TAG, "鼠标：%u 键，X/Y %u 位，滚轮%s", io.layout.buttons.size, io.layout.x.size, io.layout.wheel.size ? "有" : "无");
}

// 开介面前后的共用资讯，给 iface_order.c 排次序
static void list_open(iface_info_t o[MAX_IFACES])
{
    portENTER_CRITICAL(&lock);
    for (int i = 0; i < MAX_IFACES; i++) {
        const iface_t *f = &ifaces[i];
        o[i] = (iface_info_t){.addr = f->addr, .used = f->handle, .boot = f->boot, .kbd = f->kbd, .mouse = f->mouse, .seen = f->seen_kbd || f->seen_mouse,
                              .real_kbd = f->kbd && (f->sure || f->seen_kbd), .real_mouse = f->mouse && (f->sure || f->seen_mouse)};
    }
    portEXIT_CRITICAL(&lock);
}

static iface_t *open_iface(hid_host_device_handle_t h, const hid_host_dev_params_t *p, bool boot, bool sure)
{
    iface_t *f = NULL;
    portENTER_CRITICAL(&lock);
    for (int i = 0; i < MAX_IFACES && !f; i++) if (!ifaces[i].handle) f = &ifaces[i];
    if (f) *f = (iface_t){.handle = h, .addr = p->addr, .boot = boot, .sure = sure};
    portEXIT_CRITICAL(&lock);
    if (!f) return NULL;

    const hid_host_device_config_t cfg = {.callback = interface_cb, .callback_arg = f};
    esp_err_t err = hid_host_device_open(h, &cfg);
    if (err == ESP_OK) return f;
    ESP_LOGW(TAG, "设备 %u 介面 %u 打不开：%s（可能 USB 通道不足）", p->addr, p->iface_num, esp_err_to_name(err));
    free_iface(f);
    return NULL;
}

static bool close_iface(iface_t *f)
{
    hid_host_device_handle_t h = f->handle;
    bool was_started = f->started;
    if (hid_host_device_close(h) != ESP_OK) { if (was_started) hid_host_device_start(h); return false; }
    free_iface(f);
    ESP_LOGW(TAG, "USB 通道不够，关掉一个没用过的附带介面，让给真正的键鼠");
    return true;
}

// 还没开的介面。报到后先不开，等 USB 安静下来（同时插著的都认完）再照 iface_order.h 的次序开：
// 一来真正的键鼠先拿到通道，二来低速键盘一开始读，同一个 Hub 上的低速鼠标就容易识别失败（晶片一个时段只能发一次低速封包）
typedef struct { hid_host_device_handle_t handle; uint8_t addr, iface, proto, tries; bool boot, first, stuck; uint32_t at; } wait_t;   // stuck：没有通道可开，等有空位
#define WAITS     12
static wait_t waits[WAITS];
static uint32_t last_connect;                              // 最后一次有介面报到
#define QUIET_MS  400       // 这么久没有新介面、也没有设备还在识别，就开始开
#define WAIT_MAX  3000      // 有设备卡在识别时最多等这么久
#define SETTLE_MS 2000      // 有标准介面的设备的其他介面，等 USB 安静这么久才看
#define OPEN_TRIES 3

static bool still_there(const wait_t *w)
{
    hid_host_dev_params_t p;
    return hid_host_device_get_params(w->handle, &p) == ESP_OK && p.addr == w->addr && p.iface_num == w->iface;
}

static void on_connected(hid_host_device_handle_t h)
{
    hid_host_dev_params_t p;
    if (hid_host_device_get_params(h, &p) != ESP_OK) return;
    last_connect = now_ms();
    room = true;
    const bool boot = p.sub_class == HID_SUBCLASS_BOOT_INTERFACE && (p.proto == HID_PROTOCOL_KEYBOARD || p.proto == HID_PROTOCOL_MOUSE);
    bool first = boot;
    wait_t *slot = NULL;
    for (int i = 0; i < WAITS; i++) {
        wait_t *w = &waits[i];
        if (w->handle && !still_there(w)) w->handle = NULL;   // 已拔出
        if (w->handle) first &= !w->boot || w->addr != p.addr;
        else if (!slot) slot = w;
    }
    for (int i = 0; i < MAX_IFACES; i++) first &= !ifaces[i].handle || !ifaces[i].boot || ifaces[i].addr != p.addr;
    if (!slot) { ESP_LOGW(TAG, "介面太多，略过"); return; }
    *slot = (wait_t){.handle = h, .addr = p.addr, .iface = p.iface_num, .proto = p.proto, .boot = boot, .first = first, .at = last_connect};
}

// 打开并设定好，先不开始读。回传 false = 打不开，下次再试
static bool open_one(const wait_t *w, int rank)
{
    const hid_host_dev_params_t p = {.addr = w->addr, .iface_num = w->iface};
    iface_t *f = open_iface(w->handle, &p, w->boot, rank < 2);
    if (!f) return false;
    if (w->boot) {
        if (w->proto == HID_PROTOCOL_KEYBOARD) setup_keyboard(w->handle, f);
        else setup_mouse(w->handle, f);
    } else {
        iface_info_t o[MAX_IFACES], me = {.addr = w->addr};
        bool kbd, mouse;
        list_open(o);
        o[f - ifaces].used = false;                        // 自己不算
        iface_have(&me, o, MAX_IFACES, &kbd, &mouse);
        size_t len = 0;
        const uint8_t *desc = hid_host_get_report_descriptor(w->handle, &len);   // 驱动规定要先打开才能读
        hid_iface_t io;
        if (!hid_iface_other(&io, desc, len, kbd, mouse)) {                      // 不是键鼠，把通道还回去
            if (f->handle) { hid_host_device_close(w->handle); free_iface(f); }
            return true;
        }
        f->io = io;
    }
    portENTER_CRITICAL(&lock);
    if (f->handle) { f->kbd = f->io.kbd; f->mouse = f->io.mouse; }               // 设定到一半被拔掉就不算
    portEXIT_CRITICAL(&lock);
    return true;
}

static void open_waiting(uint32_t now)
{
    usb_host_lib_info_t info;
    uint8_t addr[16];
    int n = 0;
    bool any = false, late = false;
    for (int i = 0; i < WAITS; i++) if (waits[i].handle) {
        any = true;
        if (room) { waits[i].stuck = false; waits[i].tries = 0; }
        late |= !waits[i].stuck && now - waits[i].at >= WAIT_MAX;
    }
    room = false;
    if (!any || usb_host_lib_info(&info) != ESP_OK || usb_host_device_addr_list_fill(sizeof addr, addr, &n) != ESP_OK) return;
    if (!late && (now - last_connect < QUIET_MS || info.num_devices > n)) return;

    bool skip[WAITS] = {0};
    while (true) {
        iface_info_t w[WAITS], o[MAX_IFACES];
        int best = -1, rank = 9;
        for (int i = 0; i < WAITS; i++) w[i] = (iface_info_t){.addr = waits[i].addr, .used = waits[i].handle, .boot = waits[i].boot, .first = waits[i].first,
                                                              .kbd = waits[i].boot && waits[i].proto == HID_PROTOCOL_KEYBOARD,
                                                              .mouse = waits[i].boot && waits[i].proto == HID_PROTOCOL_MOUSE};
        list_open(o);
        for (int i = 0; i < WAITS; i++) {
            if (!w[i].used || skip[i]) continue;
            int r = iface_rank(w, WAITS, i, o, MAX_IFACES);
            if (r < 0) { waits[i].handle = NULL; continue; }
            if (waits[i].stuck && iface_victim(&w[i], r, o, MAX_IFACES) < 0) continue;
            if (r < rank && (r < 3 || now - last_connect >= SETTLE_MS)) { best = i; rank = r; }
        }
        if (best < 0) break;
        wait_t *l = &waits[best];
        skip[best] = true;
        if (!still_there(l)) { l->handle = NULL; continue; }
        if (open_one(l, rank)) { l->handle = NULL; continue; }
        int v = iface_victim(&w[best], rank, o, MAX_IFACES);
        if (v >= 0 && close_iface(&ifaces[v])) skip[best] = false;
        else if (++l->tries >= OPEN_TRIES) l->stuck = true;
    }

    for (int i = 0; i < MAX_IFACES; i++) {                 // 全部设定好才一起开始读
        iface_t *f = &ifaces[i];
        hid_host_device_handle_t h = f->handle;
        if (!h || f->started) continue;
        f->started = true;
        esp_err_t err = hid_host_device_start(h);
        ESP_LOGI(TAG, "设备 %u：%s %s%s%s", f->addr, f->kbd && f->mouse ? "键盘＋鼠标" : f->kbd ? "键盘" : "鼠标",
                 err == ESP_OK ? "就绪" : esp_err_to_name(err), f->boot ? "" : "（非 Boot）", f->sure ? "" : "（附带介面）");
        if (err == ESP_OK || !f->handle) continue;
        hid_host_device_close(h);                          // 收不到报告就不算接上，交给 watch_usb 重试
        free_iface(f);
    }
}

static void device_cb(hid_host_device_handle_t h, const hid_host_driver_event_t event, void *arg)
{
    const event_t ev = {EV_CONNECTED, h};
    if (event == HID_HOST_DRIVER_EVENT_CONNECTED) xQueueSend(events, &ev, 0);
}

static unsigned periph_map;

static void usb_lib_task(void *arg)
{
    const usb_host_config_t cfg = {.intr_flags = ESP_INTR_FLAG_LEVEL1, .peripheral_map = periph_map};
    ESP_ERROR_CHECK(usb_host_install(&cfg));
    xTaskNotifyGive(arg);
    while (true) {
        uint32_t flags;
        usb_host_lib_handle_events(portMAX_DELAY, &flags);
    }
}

// ---------------------------------------------------------------- 认不到键鼠时自动重试

static usb_host_client_handle_t client;                    // 只用来看接了哪些设备，键鼠还是 HID 驱动在管
static RTC_NOINIT_ATTR uint32_t restarts;                   // 为了救 USB 连续重新开机几次；断电后是乱数，所以高位放标记
#define RESTART_MARK 0x55534200u
static int restart_max = 3, flg_pin = -1;
static void (*restart_fn)(void);

void kminput_on_restart(void (*restart)(void), int max_restarts) { restart_fn = restart; restart_max = max_restarts; }
void kminput_overcurrent_pin(int gpio) { flg_pin = gpio; }

static void client_cb(const usb_host_client_event_msg_t *msg, void *arg) {}

// 以下用连结器的 --wrap 接在 ESP-IDF 的 USB 主机里（见 CMakeLists.txt），都在 usb_lib 任务执行；同 S3-A 的 main.c。
// 签名要和 ESP-IDF 的 usbh.h、ext_hub.h 一致（5.5.1 和 5.5.6 核对过相同），换版本时要再核对。
static volatile uint8_t hub_fails;                         // Hub 上识别失败的次数，重新连接时归零
static bool skipping;                                      // 这次关口是我们自己略过的，不是失败

esp_err_t usbh_dev_get_info(usb_device_handle_t dev, usb_device_info_t *info);
esp_err_t __real_usbh_dev_set_config_desc(usb_device_handle_t dev, const usb_config_desc_t *cfg);
esp_err_t __wrap_usbh_dev_set_config_desc(usb_device_handle_t dev, const usb_config_desc_t *cfg)
{
    // 扩展坞自带的读卡器、网卡等既耗电又占 USB 通道。
    // 在这里回错误，驱动就照识别失败处理：关掉那个口、还回通道。直接插在 USB 口上的不略过，才说得出「不是键盘或鼠标」
    usb_device_info_t info;
    if (!usb_config_useful((const uint8_t *)cfg, cfg->wTotalLength) && usbh_dev_get_info(dev, &info) == ESP_OK && info.parent.dev_hdl) {
        ESP_LOGI(TAG, "Hub 上有不是键鼠的设备，略过，把电源与通道留给键鼠");
        skipping = true;
        return ESP_ERR_NOT_SUPPORTED;
    }
    usb_config_trim((uint8_t *)cfg, cfg->wTotalLength);      // 拿掉无用的输出端点，并把间隔 0 改成 10 ms
    return __real_usbh_dev_set_config_desc(dev, cfg);
}

esp_err_t __real_ext_hub_port_disable(void *hub, uint8_t port);
esp_err_t __wrap_ext_hub_port_disable(void *hub, uint8_t port)
{
    if (!skipping) {
        ESP_LOGW(TAG, "Hub 第 %u 口的设备识别失败", port);
        if (hub_fails < 255) hub_fails++;
    }
    skipping = false;
    return __real_ext_hub_port_disable(hub, port);
}

static void look(usb_seen_t *s)
{
    static uint32_t last_reports, active;
    *s = (usb_seen_t){.conn = DWC.hprt_reg.prtconnsts, .over = flg_pin >= 0 && !gpio_get_level(flg_pin)};
    bool busy = false;
    portENTER_CRITICAL(&lock);
    for (int i = 0; i < MAX_IFACES; i++) {
        const iface_t *f = &ifaces[i];
        if (!f->handle) continue;
        s->channels++;
        s->kbd |= f->kbd && (f->sure || f->seen_kbd);
        s->mouse |= f->mouse && (f->sure || f->seen_mouse);
        busy |= f->mods || f->buttons;
        for (int k = 0; k < 6; k++) busy |= f->keys[k];
    }
    busy |= mouse_reports != last_reports;
    last_reports = mouse_reports;
    portEXIT_CRITICAL(&lock);
    if (busy) active = now_ms();
    s->idle = now_ms() - active > 2000;

    usb_host_lib_info_t info;
    uint8_t addr[16];
    int n = 0;
    if (usb_host_lib_info(&info) != ESP_OK || usb_host_device_addr_list_fill(sizeof addr, addr, &n) != ESP_OK) return;
    if (!s->conn) hub_fails = 0;
    s->fails = hub_fails;
    s->devices = info.num_devices;
    s->ready = n;
    s->channels += info.num_devices;
    if (s->kbd && s->mouse) return;                         // 都正常就不用再细看
    for (int i = 0; i < n; i++) {
        usb_device_handle_t d;
        const usb_device_desc_t *desc;
        if (usb_host_device_open(client, addr[i], &d) != ESP_OK) continue;
        if (usb_host_get_device_descriptor(d, &desc) == ESP_OK && desc->bDeviceClass == USB_CLASS_HUB) { s->hubs++; s->channels++; }
        usb_host_device_close(client, d);
    }
}

static int device_count(void)
{
    usb_host_lib_info_t info;
    return usb_host_lib_info(&info) == ESP_OK ? info.num_devices : 0;
}

// 等于帮用户拔插一次。5V 是板子直接接的，关不掉；这里是让 USB 口断开再连，Hub 和键鼠会重新报到
static void reconnect(void)
{
    memset(waits, 0, sizeof waits);
    hub_fails = 0;
    if (device_count()) {
        ESP_LOGW(TAG, "没认到键鼠，重新连接 USB 口");
        usb_host_lib_set_root_port_power(false);
        for (int i = 0; i < 40 && device_count(); i++) vTaskDelay(pdMS_TO_TICKS(50));
        vTaskDelay(pdMS_TO_TICKS(300));
        hub_fails = 0;                                     // 断开时正在识别的也会算一次失败，不要带到这一轮
        for (int i = 0; i < 20 && !device_count(); i++) {
            if (usb_host_lib_set_root_port_power(true) == ESP_OK) return;
            vTaskDelay(pdMS_TO_TICKS(50));
        }
        restarts = RESTART_MARK;                           // 口已经关了，一定要重新开机
    } else if ((restarts & 0xFF) >= restart_max) return;
    // 有东西接著，驱动却一个设备都没有登记：这时关电源会让驱动当掉，直接重新开机
    ESP_LOGW(TAG, "USB 驱动没有反应，重新开机");
    restarts++;
    if (restart_fn) restart_fn();
    esp_restart();
}

// 上次是电压不足重启的：开机后这么久都说「耗电太大」。键鼠带不动时板子会反复重启、键鼠灯一直闪，用户看不到原因
#define BROWNOUT_SHOW_MS 20000

static volatile bool hide_doubtful;   // 有设备识别失败时，没送过资料的附带介面不算接上，不然 APP 会说鼠标正常

static void watch_usb(void)
{
    static const char *const WHY[] = {"", "USB 口没有设备（没插、没有电或转接头不通）", "正在识别", "设备识别失败，自动重试中", "只认到 Hub，上面没有键鼠",
                                      "认到设备，但不是键盘或鼠标", "设备太多，USB 通道用完", "过流", "正常"};
    static usb_watch_t w;
    static uint32_t last;
    if (now_ms() - last < 250) return;
    last = now_ms();
    usb_host_client_handle_events(client, 0);
    usb_seen_t s;
    look(&s);
    uint8_t d;
    hide_doubtful = s.devices > s.ready || s.fails;
    bool again = usb_watch(&w, &s, last, &d);
    if (d != KMLINK_D_OK && last < BROWNOUT_SHOW_MS && esp_reset_reason() == ESP_RST_BROWNOUT) d = KMLINK_D_OVERCURRENT;
    if (d != usb_diag) {
        ESP_LOGI(TAG, "USB 状态：%s（设备 %u、完成 %u、失败 %u、Hub %u、通道 %u/%d）", WHY[d], s.devices, s.ready, s.fails, s.hubs, s.channels, USB_CHANNELS);
        usb_diag = d;
    }
    if (s.kbd || s.mouse) restarts = RESTART_MARK;
    if (again) reconnect();
}

// ---------------------------------------------------------------- 发送

void kminput_snapshot(kmlink_state_t *s)
{
    int n = 0;
    s->mods = s->buttons = s->flags = 0;
    memset(s->keys, 0, sizeof s->keys);
    portENTER_CRITICAL(&lock);
    for (int i = 0; i < MAX_IFACES; i++) {
        const iface_t *f = &ifaces[i];
        if (!f->handle) continue;
        if (f->kbd && (f->sure || f->seen_kbd || !hide_doubtful)) s->flags |= KMLINK_F_KEYBOARD;
        if (f->mouse && (f->sure || f->seen_mouse || !hide_doubtful)) s->flags |= KMLINK_F_MOUSE;
        s->mods |= f->mods;
        s->buttons |= f->buttons;
        for (int k = 0; k < 6 && n < 6; k++) if (f->keys[k]) s->keys[n++] = f->keys[k];
    }
    s->flags |= transfer_errors << KMLINK_F_ERR_SHIFT;
    s->diag = usb_diag;
    s->x = acc_x;
    s->y = acc_y;
    s->wheel = acc_wheel;
    portEXIT_CRITICAL(&lock);
}

uint32_t kminput_mouse_reports(void) { return mouse_reports; }

static void event_task(void *arg)
{
    event_t ev;
    while (true) {
        if (!xQueueReceive(events, &ev, pdMS_TO_TICKS(50))) { open_waiting(now_ms()); watch_usb(); continue; }
        if (ev.type == EV_CONNECTED) {
            on_connected(ev.handle);
        } else {
            vTaskDelay(pdMS_TO_TICKS(10));
            hid_host_dev_params_t p;
            if (hid_host_device_get_params(ev.handle, &p) != ESP_OK) continue;   // 已拔出
            ESP_LOGW(TAG, "设备 %u 传输错误，重新启动", p.addr);
            if (hid_host_device_stop(ev.handle) != ESP_OK || hid_host_device_start(ev.handle) == ESP_OK) continue;
            for (int i = 0; i < MAX_IFACES; i++) if (ifaces[i].handle == ev.handle) {     // 起不来了：当成没接上，让 watch_usb 重试
                hid_host_device_close(ev.handle);
                free_iface(&ifaces[i]);
            }
        }
    }
}

void kminput_start(unsigned peripheral_map, int core, void (*on_change)(void))
{
    changed = on_change;
    periph_map = peripheral_map;
    events = xQueueCreate(16, sizeof(event_t));
    assert(events);
    xTaskCreatePinnedToCore(usb_lib_task, "usb_lib", 4096, xTaskGetCurrentTaskHandle(), 9, NULL, core);
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

    const hid_host_driver_config_t hid = {
        .create_background_task = true,
        .task_priority = 10,
        .stack_size = 4096,
        .core_id = core,
        .callback = device_cb,
    };
    ESP_ERROR_CHECK(hid_host_install(&hid));
    const usb_host_client_config_t cc = {.max_num_event_msg = 10, .async = {.client_event_callback = client_cb}};
    ESP_ERROR_CHECK(usb_host_client_register(&cc, &client));
    if (esp_reset_reason() != ESP_RST_SW || (restarts & ~0xFFu) != RESTART_MARK) restarts = RESTART_MARK;
    // 插入后的设定（SET_PROTOCOL、SET_IDLE）是控制请求，不能在 HID 驱动的回呼里做，交给这个任务
    xTaskCreatePinnedToCore(event_task, "kminput", 5120, NULL, 8, NULL, core);
    ESP_LOGI(TAG, "等待键鼠接入");
}
