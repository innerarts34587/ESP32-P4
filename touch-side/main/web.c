// S3-B 的 Wi-Fi 热点和网页版键位编辑。
// 开机时热点关闭；按一下 BOOT 打开（板上的灯亮蓝色），再按一下或 5 分钟没人用网页就关闭。
// 手机或电脑连上热点 CHY-xxxx，打开 http://192.168.4.1/CHY.html。网页、Wi-Fi 和 lwIP 都在核心 0，
// 映射回圈和 USB 在核心 1。
// P4 单板（KM_SINGLE）没有 Wi-Fi：按 BOOT 重新开机变成 USB 网卡（p4-single/main/usb_net.c），网页和 API 相同。
#include "web.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_attr.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "esp_netif.h"
#include "esp_timer.h"
#ifdef KM_SINGLE
#include "usb_net.h"
#else
#include "driver/rmt_tx.h"
#include "esp_wifi.h"
#endif
#include "nvs.h"
#include "applink.h"
#include "hand.h"
#include "profile.h"
#include "usb.h"
#include "usbid.h"
#include "usb_pairs.h"

#define DEFAULT_PASS "chylab123"
#define TX_POWER     34          // 单位 0.25 dBm = 8.5 dBm：同一个房间够用，少耗手机的电、少发热
#define KEY_RING     64
#ifdef KM_SINGLE
#define BOOT_GPIO    35          // WT9932P4-TINY 的 BOOT 键
#else
#define BOOT_GPIO    0           // 开发板的 BOOT 键；开机后可当普通按键，只有插电时按住才会进烧录模式
#endif
#define IDLE_OFF_MS  (5 * 60 * 1000)
#ifndef KM_SINGLE
static const int LED_GPIO[] = {38, 48};   // 开发板的 RGB 灯：DevKitC-1 v1.1 在 38，v1.0 在 48，两个都驱动
#endif

static const char *TAG = "web";

extern const char html_start[] asm("_binary_CHY_html_start");
extern const char html_end[] asm("_binary_CHY_html_end");
extern const char js_start[] asm("_binary_profile_js_start");
extern const char js_end[] asm("_binary_profile_js_end");
extern const char hand_js_start[] asm("_binary_hand_js_start");
extern const char hand_js_end[] asm("_binary_hand_js_end");

static char ssid[16];             // 网页上显示的名称：Wi-Fi 热点，或 P4 的编号
#ifndef KM_SINGLE
static char pass[64];
#endif
static volatile uint32_t last_use_ms;      // 最后一次有人用网页（或连上热点）
static volatile bool want_off;
#ifndef KM_SINGLE
static volatile bool want_config, want_restart, want_on;
// 网页切换输出模式要重新开机；开机后热点预设是关的，用这个记号让热点自动打开，网页重新连上就能继续
#define RESUME_MAGIC 0x57494649u
static RTC_NOINIT_ATTR uint32_t wifi_resume;
static bool wifi_on;
#endif

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }
static void used(void) { last_use_ms = now_ms(); }

// ---------------------------------------------------------------- 编辑中按下的键

static portMUX_TYPE ring_lock = portMUX_INITIALIZER_UNLOCKED;
static uint8_t ring[KEY_RING][2];
static uint32_t ring_count;                // 累计笔数；网页用它问「从第几笔之后」

void web_key_event(uint8_t code, bool down)
{
    portENTER_CRITICAL(&ring_lock);
    ring[ring_count % KEY_RING][0] = code;
    ring[ring_count % KEY_RING][1] = down;
    ring_count++;
    portEXIT_CRITICAL(&ring_lock);
}

// ---------------------------------------------------------------- 网页

static esp_err_t send_text(httpd_req_t *r, const char *type, const char *start, const char *end)
{
    httpd_resp_set_type(r, type);
    httpd_resp_set_hdr(r, "Cache-Control", "no-cache");
    return httpd_resp_send(r, start, end - start - 1);       // EMBED_TXTFILES 在结尾多加了 \0
}

static esp_err_t get_html(httpd_req_t *r) { used(); return send_text(r, "text/html; charset=utf-8", html_start, html_end); }
static esp_err_t get_hand_js(httpd_req_t *r) { return send_text(r, "application/javascript; charset=utf-8", hand_js_start, hand_js_end); }
static esp_err_t get_js(httpd_req_t *r) { return send_text(r, "application/javascript; charset=utf-8", js_start, js_end); }


static esp_err_t send_json(httpd_req_t *r, const char *s)
{
    httpd_resp_set_type(r, "application/json");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    return httpd_resp_sendstr(r, s);
}

// 其他网址一律转到编辑页，打错大小写或只打 IP 也进得来
static esp_err_t not_found(httpd_req_t *r, httpd_err_code_t err)
{
    httpd_resp_set_status(r, "302 Found");
    httpd_resp_set_hdr(r, "Location", "/CHY.html");
    return httpd_resp_send(r, NULL, 0);
}

static esp_err_t get_profile(httpd_req_t *r)
{
    static uint8_t buf[PROFILE_MAX_LEN];
    uint8_t rev[2];
    app_profile_rev(rev);                                     // 先取版本再取内容：中间有人写入的话，下次轮询会再读一次
    uint16_t n = app_on_get_profile(buf, sizeof buf);
    char hdr[8];
    snprintf(hdr, sizeof hdr, "%u", rev[0]);
    httpd_resp_set_type(r, "application/octet-stream");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    httpd_resp_set_hdr(r, "X-Rev", hdr);
    return httpd_resp_send(r, (const char *)buf, n);
}

static int read_body(httpd_req_t *r, uint8_t *buf, size_t max)
{
    if (r->content_len > max) return -1;
    size_t got = 0;
    while (got < r->content_len) {
        int n = httpd_req_recv(r, (char *)buf + got, r->content_len - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (n <= 0) return -1;
        got += n;
    }
    return got;
}

static esp_err_t post_profile(httpd_req_t *r)
{
    static uint8_t buf[PROFILE_MAX_LEN];
    int n = read_body(r, buf, sizeof buf);
    uint8_t ok = n > 0 ? app_on_set_profile(EDIT_WEB, buf, n) : 0;
    uint8_t rev[2];
    app_profile_rev(rev);
    char out[40];
    snprintf(out, sizeof out, "{\"result\":%u,\"r\":%u}", ok, rev[0]);
    return send_json(r, out);
}

// 轮盘轨迹（格式见 common/mapper/hand.h）：读回是空的表示没有；写入 n = 0 表示清除，恢复内建轮盘
static esp_err_t get_hand(httpd_req_t *r)
{
    static uint8_t buf[HAND_MAX_LEN];
    uint16_t n = app_on_get_hand(buf, sizeof buf);
    httpd_resp_set_type(r, "application/octet-stream");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    return httpd_resp_send(r, (const char *)buf, n);
}

static esp_err_t post_hand(httpd_req_t *r)
{
    static uint8_t buf[HAND_MAX_LEN];
    int n = read_body(r, buf, sizeof buf);
    char out[24];
    snprintf(out, sizeof out, "{\"result\":%u}", n > 0 ? app_on_set_hand(EDIT_WEB, buf, n) : 0);
    return send_json(r, out);
}

// 网页约每 150ms 问一次：保持或结束编辑模式、取走新按下的键、目前的触点（测试画面用）
static esp_err_t get_poll(httpd_req_t *r)
{
    char q[64] = "", v[16];
    uint32_t since = 0;
    bool edit = false;
    used();
    if (httpd_req_get_url_query_str(r, q, sizeof q) == ESP_OK) {
        if (httpd_query_key_value(q, "since", v, sizeof v) == ESP_OK) since = strtoul(v, NULL, 10);
        if (httpd_query_key_value(q, "edit", v, sizeof v) == ESP_OK) edit = v[0] == '1';
    }
    app_on_edit(EDIT_WEB, edit);

    uint8_t keys[KEY_RING][2];
    portENTER_CRITICAL(&ring_lock);
    uint32_t count = ring_count, from = since;
    if (from > count) from = count;                           // 板子重开过，旧的序号作废
    if (count - from > KEY_RING) from = count - KEY_RING;     // 太久没问，只给最近的
    for (uint32_t i = from; i < count; i++) memcpy(keys[i - from], ring[i % KEY_RING], 2);
    portEXIT_CRITICAL(&ring_lock);

    static char out[1024];
    uint8_t rev[2];
    app_profile_rev(rev);
    int n = snprintf(out, sizeof out, "{\"f\":%u,\"a\":%u,\"r\":%u,\"w\":%u,\"s\":%lu,\"k\":[", app_on_flags(), app_on_diag(), rev[0], rev[1], (unsigned long)count);
    for (uint32_t i = 0; i < count - from; i++)
        n += snprintf(out + n, sizeof out - n, "%s[%u,%u]", i ? "," : "", keys[i][0], keys[i][1]);
    touch_t t[MAPPER_SLOTS];
    app_touches(t);
    n += snprintf(out + n, sizeof out - n, "],\"t\":[");
    for (int i = 0, first = 1; i < MAPPER_SLOTS; i++) {
        if (!t[i].down) continue;
        n += snprintf(out + n, sizeof out - n, "%s[%.4f,%.4f]", first ? "" : ",", t[i].x, t[i].y);
        first = 0;
    }
    uint8_t c[5];
    app_cursor_state(c);
    uint8_t hd[5];
    app_hand_info(hd);                                        // h：目前轨迹的编号，0 = 没有；网页看到变了就重读
    snprintf(out + n, sizeof out - n, "],\"h\":%lu,\"c\":[%u,%.4f,%.4f]}", (unsigned long)(hd[0] | hd[1] << 8 | hd[2] << 16 | (uint32_t)hd[3] << 24), c[0], (c[1] | c[2] << 8) / 65535.f, (c[3] | c[4] << 8) / 65535.f);
    return send_json(r, out);
}

static esp_err_t get_info(httpd_req_t *r)
{
    char out[704];
    unsigned opts = app_usb_options();
    uint32_t d[6];
    uint16_t gx, gy;
    app_diag(d);
    app_get_dummy(&gx, &gy);
    snprintf(out, sizeof out, "{\"ssid\":\"%s\",\"pair\":%d,\"pairs\":%u,\"ids\":\"%04X:%04X\",\"maker\":%d,\"iface\":%d,\"revision\":%d,\"manufacturer\":\"%s\",\"interface\":\"%s\",\"bcd\":\"0x%04X\",\"rename\":%d,\"product\":\"%s\",\"fresh\":%d,\"sn\":\"%s\",\"ios\":%d,\"dummy\":[%.4f,%.4f],\"retap\":%u,\"format\":%d,\"drops\":%lu,\"aboots\":%lu,\"appgaps\":%lu,\"longest\":%lu,\"crc\":%lu,\"aerr\":%lu,\"up\":%lu}",
             ssid, !!(opts & ID_BIT(ID_PAIR)), (unsigned)USB_PAIR_COUNT, (unsigned)usb_vid(), (unsigned)usb_pid(), !!(opts & ID_BIT(ID_MAKER)), !!(opts & ID_BIT(ID_INTERFACE)), !!(opts & ID_BIT(ID_REVISION)),
             usb_maker(), usb_interface_name(), (unsigned)usb_device_revision(),
             !!(opts & ID_BIT(ID_PRODUCT)), usb_product(), !!(opts & ID_BIT(ID_SERIAL)), usb_fresh_serial() ? usb_fresh_serial() : "", usb_ios(), gx / 65535.f, gy / 65535.f, (unsigned)app_get_retap(), PROFILE_VERSION, (unsigned long)d[0], (unsigned long)d[1], (unsigned long)d[2], (unsigned long)d[3], (unsigned long)d[4], (unsigned long)d[5],
             (unsigned long)(now_ms() / 1000));
    return send_json(r, out);
}

#ifndef KM_SINGLE
// ---------------------------------------------------------------- Wi-Fi

static void apply_wifi(void)
{
    wifi_config_t c = {.ap = {.channel = 6, .max_connection = 3, .authmode = WIFI_AUTH_WPA2_PSK}};
    memcpy(c.ap.ssid, ssid, strlen(ssid));
    c.ap.ssid_len = strlen(ssid);
    memcpy(c.ap.password, pass, strlen(pass));
    esp_err_t err = esp_wifi_set_config(WIFI_IF_AP, &c);
    if (err != ESP_OK) ESP_LOGE(TAG, "Wi-Fi 设定失败：%s", esp_err_to_name(err));
}

// 改密码：先回复网页，稍后才在 wifi_task 套用（套用时所有连线会断开）
static esp_err_t post_wifi(httpd_req_t *r)
{
    uint8_t buf[64];
    int n = read_body(r, buf, sizeof buf - 1);
    bool ok = n >= 8 && n <= 63;
    for (int i = 0; ok && i < n; i++) ok = buf[i] >= 0x20 && buf[i] <= 0x7E;
    if (ok) {
        nvs_handle_t h;
        ok = nvs_open("wifi", NVS_READWRITE, &h) == ESP_OK;
        if (ok) {
            buf[n] = 0;
            ok = nvs_set_str(h, "pass", (char *)buf) == ESP_OK && nvs_commit(h) == ESP_OK;
            nvs_close(h);
        }
        if (ok) {
            memcpy(pass, buf, n + 1);
            want_config = true;
            ESP_LOGI(TAG, "Wi-Fi 密码已更改");
        }
    }
    return send_json(r, ok ? "{\"ok\":1}" : "{\"ok\":0}");
}
#endif

// 输出模式：内容 "0" = Android、"1" = iOS。存好后回复，稍后在 wifi_task 重新开机
static esp_err_t post_output(httpd_req_t *r)
{
    uint8_t buf[4];
    int n = read_body(r, buf, sizeof buf);
    bool ok = n == 1 && (buf[0] == '0' || buf[0] == '1');
    if (ok && (buf[0] == '1') != usb_ios()) {
        ok = app_set_ios(buf[0] == '1');
#ifdef KM_SINGLE
        if (ok) usb_net_mode(buf[0] == '1');        // 现在是网卡，不用马上重开；回游戏时本来就会重新开机
#else
        if (ok) want_restart = true;
#endif
    }
    return send_json(r, ok ? "{\"ok\":1}" : "{\"ok\":0}");
}

static esp_err_t post_usb_option(httpd_req_t *r)
{
    unsigned option = (uintptr_t)r->user_ctx;
    uint8_t buf[4];
    int n = read_body(r, buf, sizeof buf);
    bool ok = n == 1 && (buf[0] == '0' || buf[0] == '1');
    if (option >= ID_COUNT) ok = false;
    if (ok && (buf[0] == '1') != !!(app_usb_options() & ID_BIT(option))) {
        ok = app_set_usb_option(option, buf[0] == '1');
#ifndef KM_SINGLE
        if (ok) want_restart = true;
#endif
    }
    return send_json(r, ok ? "{\"ok\":1}" : "{\"ok\":0}");
}

// 垫底手指位置：「x,y」，游戏画面比例 0..1
static esp_err_t post_dummy(httpd_req_t *r)
{
    char buf[32];
    int n = read_body(r, (uint8_t *)buf, sizeof buf - 1);
    float x, y;
    bool ok = n > 0;
    if (ok) { buf[n] = 0; ok = sscanf(buf, "%f,%f", &x, &y) == 2 && x >= 0 && x <= 1 && y >= 0 && y <= 1; }
    if (ok) ok = app_set_dummy((uint16_t)(x * 65535 + .5f), (uint16_t)(y * 65535 + .5f));
    return send_json(r, ok ? "{\"ok\":1}" : "{\"ok\":0}");
}

// iOS 三指防卡视角抬手档位（毫秒）：0（关闭）、12、18（预设）、28、45
static esp_err_t post_retap(httpd_req_t *r)
{
    char buf[16];
    int n = read_body(r, (uint8_t *)buf, sizeof buf - 1);
    int ms = -1;
    bool ok = n > 0;
    if (ok) { buf[n] = 0; ok = sscanf(buf, "%d", &ms) == 1 && ms >= 0 && ms <= 255; }
    if (ok) ok = app_set_retap((uint8_t)ms);
    return send_json(r, ok ? "{\"ok\":1}" : "{\"ok\":0}");
}

static esp_err_t post_off(httpd_req_t *r)
{
    want_off = true;
    return send_json(r, "{\"ok\":1}");
}

#define TRY(x) do { esp_err_t e_ = (x); if (e_ != ESP_OK) { ESP_LOGE(TAG, "%s：%s", #x, esp_err_to_name(e_)); return false; } } while (0)

static bool http_start(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.core_id = 0;
    cfg.stack_size = 6144;
    cfg.max_uri_handlers = 26;
    cfg.max_open_sockets = 5;
    cfg.lru_purge_enable = true;
    httpd_handle_t srv;
    TRY(httpd_start(&srv, &cfg));
    const httpd_uri_t uris[] = {
        {.uri = "/CHY.html", .method = HTTP_GET, .handler = get_html},
        {.uri = "/profile.js", .method = HTTP_GET, .handler = get_js},
        {.uri = "/hand.js", .method = HTTP_GET, .handler = get_hand_js},
        {.uri = "/api/hand", .method = HTTP_GET, .handler = get_hand},
        {.uri = "/api/hand", .method = HTTP_POST, .handler = post_hand},
        {.uri = "/api/profile", .method = HTTP_GET, .handler = get_profile},
        {.uri = "/api/profile", .method = HTTP_POST, .handler = post_profile},
        {.uri = "/api/poll", .method = HTTP_GET, .handler = get_poll},
        {.uri = "/api/info", .method = HTTP_GET, .handler = get_info},
#ifndef KM_SINGLE
        {.uri = "/api/wifi", .method = HTTP_POST, .handler = post_wifi},
#endif
        {.uri = "/api/wifi/off", .method = HTTP_POST, .handler = post_off},
        {.uri = "/api/output", .method = HTTP_POST, .handler = post_output},
        {.uri = "/api/dummy", .method = HTTP_POST, .handler = post_dummy},
        {.uri = "/api/retap", .method = HTTP_POST, .handler = post_retap},
        {.uri = "/api/pair", .method = HTTP_POST, .handler = post_usb_option, .user_ctx = (void *)ID_PAIR},
        {.uri = "/api/rename", .method = HTTP_POST, .handler = post_usb_option, .user_ctx = (void *)ID_PRODUCT},
        {.uri = "/api/fresh", .method = HTTP_POST, .handler = post_usb_option, .user_ctx = (void *)ID_SERIAL},
        {.uri = "/api/maker", .method = HTTP_POST, .handler = post_usb_option, .user_ctx = (void *)ID_MAKER},
        {.uri = "/api/iface", .method = HTTP_POST, .handler = post_usb_option, .user_ctx = (void *)ID_INTERFACE},
        {.uri = "/api/revision", .method = HTTP_POST, .handler = post_usb_option, .user_ctx = (void *)ID_REVISION},
    };
    for (size_t i = 0; i < sizeof uris / sizeof uris[0]; i++) httpd_register_uri_handler(srv, &uris[i]);
    httpd_register_err_handler(srv, HTTPD_404_NOT_FOUND, not_found);
    return true;
}

#ifdef KM_SINGLE
// ---------------------------------------------------------------- P4：BOOT 键切换游戏／调键位

// BOOT 放开时才重新开机：按著重开，晶片可能以为要进烧录模式
static void button_task(void *arg)
{
    int low = 0;
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(20));
        if (gpio_get_level(BOOT_GPIO) == 0) { if (low < 1000) low++; continue; }
        const bool pressed = low >= 2;                     // 按住 40ms 才算，避免弹跳
        low = 0;
        if (pressed) p4_net_reboot(!p4_net_mode());
        if (want_off) { vTaskDelay(pdMS_TO_TICKS(400)); p4_net_reboot(false); }       // 网页按「完成」：先让回复送出去
        if (p4_net_mode() && (int32_t)(now_ms() - last_use_ms) > IDLE_OFF_MS) { ESP_LOGI(TAG, "5 分钟没人用网页"); p4_net_reboot(false); }
    }
}

void web_start(void)
{
    uint8_t mac[6];
    esp_efuse_mac_get_default(mac);
    snprintf(ssid, sizeof ssid, "P4-%02X%02X", mac[4], mac[5]);
    const gpio_config_t boot = {.pin_bit_mask = 1ULL << BOOT_GPIO, .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE};
    gpio_config(&boot);
    if (p4_net_mode()) {
        used();
        if (esp_event_loop_create_default() != ESP_OK || !p4_net_start() || !http_start()) ESP_LOGE(TAG, "网页打不开，按 BOOT 回游戏模式");
    }
    xTaskCreatePinnedToCore(button_task, "boot_btn", 4096, NULL, 3, NULL, 0);
}

#else
// ---------------------------------------------------------------- 灯和 BOOT 键

static rmt_channel_handle_t led_ch[2];
static rmt_encoder_handle_t led_enc;

static void led_init(void)
{
    // WS2812：10MHz 计时，0 = 高 0.4us 低 0.8us，1 = 高 0.8us 低 0.4us
    const rmt_bytes_encoder_config_t e = {
        .bit0 = {.level0 = 1, .duration0 = 4, .level1 = 0, .duration1 = 8},
        .bit1 = {.level0 = 1, .duration0 = 8, .level1 = 0, .duration1 = 4},
        .flags.msb_first = 1,
    };
    if (rmt_new_bytes_encoder(&e, &led_enc) != ESP_OK) return;
    for (int i = 0; i < 2; i++) {
        const rmt_tx_channel_config_t c = {.gpio_num = LED_GPIO[i], .clk_src = RMT_CLK_SRC_DEFAULT,
                                           .resolution_hz = 10 * 1000 * 1000, .mem_block_symbols = 48, .trans_queue_depth = 2};
        if (rmt_new_tx_channel(&c, &led_ch[i]) == ESP_OK) rmt_enable(led_ch[i]);
        else led_ch[i] = NULL;
    }
}

static void led(bool blue)
{
    const uint8_t grb[3] = {0, 0, blue ? 40 : 0};
    const rmt_transmit_config_t t = {0};
    for (int i = 0; i < 2; i++) {
        if (!led_ch[i]) continue;
        rmt_transmit(led_ch[i], led_enc, grb, sizeof grb, &t);
        rmt_tx_wait_all_done(led_ch[i], 50);
    }
}

static bool net_init(void);

static void wifi_set(bool on)
{
    if (on == wifi_on) return;
    if (on && !net_init()) return;
    esp_err_t err = on ? esp_wifi_start() : esp_wifi_stop();
    if (err != ESP_OK) { ESP_LOGE(TAG, "Wi-Fi %s失败：%s", on ? "打开" : "关闭", esp_err_to_name(err)); return; }
    if (on) { esp_wifi_set_max_tx_power(TX_POWER); used(); }
    wifi_on = on;
    led(on);
    if (on) ESP_LOGI(TAG, "Wi-Fi 热点 %s 已打开，密码 %s，打开 http://192.168.4.1/CHY.html", ssid, pass);
    else ESP_LOGI(TAG, "Wi-Fi 热点已关闭");
}

static void on_wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data) { used(); }

// 所有开关都在这里做，避免网页、按键和逾时同时去开关 Wi-Fi
static void wifi_task(void *arg)
{
    int low = 0;
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(20));
        low = gpio_get_level(BOOT_GPIO) == 0 ? low + 1 : 0;
        if (low == 2) wifi_set(!wifi_on);                  // 按住 40ms 才算一次，避免弹跳；放开前不会再触发
        if (want_on) { want_on = false; wifi_set(true); }
        if (want_off) { want_off = false; vTaskDelay(pdMS_TO_TICKS(300)); wifi_set(false); }   // 先让回复送出去
        if (want_config) { want_config = false; vTaskDelay(pdMS_TO_TICKS(300)); apply_wifi(); }
        if (want_restart) {
            ESP_LOGI(TAG, "设定改了，重新开机（热点会自动打开）");
            vTaskDelay(pdMS_TO_TICKS(500));         // 先让回复送出去
            wifi_resume = RESUME_MAGIC;
            usb_disconnect();
            vTaskDelay(pdMS_TO_TICKS(300));
            esp_restart();
        }
        if (wifi_on && (int32_t)(now_ms() - last_use_ms) > IDLE_OFF_MS) { ESP_LOGI(TAG, "5 分钟没人用网页"); wifi_set(false); }
    }
}

// 第一次按 BOOT 才启动 Wi-Fi 和网页伺服器：平常打游戏时 Wi-Fi 驱动完全不载入
static bool net_init(void)
{
    static bool ready, failed;
    if (ready || failed) return ready;
    failed = true;                          // Wi-Fi 出问题只关掉网页功能，不影响映射；失败后不再重试
    TRY(esp_netif_init());
    TRY(esp_event_loop_create_default());
    if (!esp_netif_create_default_wifi_ap()) { ESP_LOGE(TAG, "建立网路介面失败"); return false; }
    wifi_init_config_t ic = WIFI_INIT_CONFIG_DEFAULT();
    TRY(esp_wifi_init(&ic));
    TRY(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    TRY(esp_wifi_set_mode(WIFI_MODE_AP));
    apply_wifi();
    esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_AP_STACONNECTED, on_wifi_event, NULL);

    TRY(http_start() ? ESP_OK : ESP_FAIL);
    failed = false;
    ready = true;
    return true;
}

void web_start(void)
{
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    snprintf(ssid, sizeof ssid, "CHY-%02X%02X", mac[4], mac[5]);
    strcpy(pass, DEFAULT_PASS);
    nvs_handle_t h;
    if (nvs_open("wifi", NVS_READONLY, &h) == ESP_OK) {
        size_t len = sizeof pass;
        if (nvs_get_str(h, "pass", pass, &len) != ESP_OK) strcpy(pass, DEFAULT_PASS);
        nvs_close(h);
    }

    const gpio_config_t boot = {.pin_bit_mask = 1ULL << BOOT_GPIO, .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE};
    gpio_config(&boot);
    led_init();
    led(false);
    const bool resume = wifi_resume == RESUME_MAGIC && esp_reset_reason() == ESP_RST_SW;
    wifi_resume = 0;
    xTaskCreatePinnedToCore(wifi_task, "wifi_btn", 6144, NULL, 3, NULL, 0);   // Wi-Fi 和网页伺服器在这里第一次初始化
    if (resume) want_on = true;
    ESP_LOGI(TAG, "按 BOOT 打开 Wi-Fi 热点 %s 调整键位", ssid);
}
#endif
