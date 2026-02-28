#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_err.h"
#include "esp_log.h"
#include "esp_check.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "nvs_flash.h"
#include "esp_http_client.h"

#include "esp_lvgl_port.h"

#include "bsp_display.h"
#include "bsp_touch.h"
#include "bsp_i2c.h"
#include "bsp_pwr.h"

#include "lvgl.h"

static const char *TAG = "AI_COMPANION";

#define WIFI_SSID     "SPLab"
#define WIFI_PASS     "iic123456"
#define SERVER_HOST   "192.168.28.238"
#define SERVER_PORT   9090

static esp_netif_t *sta_netif = NULL;
static char current_task_id[32] = {0};
static bool task_in_progress = false;

#define MAX_SESSIONS  4
#define MAX_MESSAGES  20
#define LCD_HRES      240
#define LCD_VRES      280

typedef enum { MSG_USER, MSG_AI } msg_type_t;

typedef struct {
    char content[128];
    msg_type_t type;
    time_t timestamp;
} message_t;

typedef struct {
    char id[16];
    char title[32];
    message_t messages[MAX_MESSAGES];
    uint8_t msg_count;
} session_t;

static session_t sessions[MAX_SESSIONS];
static uint8_t session_count = 0;
static uint8_t current_session_idx = 0;

static lv_obj_t *msg_container = NULL;
static lv_obj_t *session_indicator = NULL;
static lv_obj_t *task_panel = NULL;
static lv_obj_t *task_status_label = NULL;
static lv_obj_t *task_progress_bar = NULL;
static lv_obj_t *record_btn = NULL;

static esp_lcd_panel_io_handle_t io_handle = NULL;
static esp_lcd_panel_handle_t panel_handle = NULL;
static esp_lcd_touch_handle_t touch_handle = NULL;
static lv_display_t *lvgl_disp = NULL;
static lv_indev_t *lvgl_touch_indev = NULL;
static i2c_master_bus_handle_t i2c_bus_handle;

static void lvgl_port_touchpad_read(lv_indev_t *indev_drv, lv_indev_data_t *data)
{
    if (!indev_drv || !data) { data->state = LV_INDEV_STATE_RELEASED; return; }
    esp_lcd_touch_handle_t handle = (esp_lcd_touch_handle_t)lv_indev_get_driver_data(indev_drv);
    if (!handle) { data->state = LV_INDEV_STATE_RELEASED; return; }
    uint16_t x[1] = {0}, y[1] = {0};
    uint8_t cnt = 0;
    esp_lcd_touch_read_data(handle);
    bool pressed = esp_lcd_touch_get_coordinates(handle, x, y, NULL, &cnt, 1);
    if (pressed && cnt > 0) {
        data->point.x = x[0];
        data->point.y = y[0];
        data->state = LV_INDEV_STATE_PRESSED;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
    }
}

static void create_new_session(void)
{
    if (session_count >= MAX_SESSIONS) return;
    session_t *s = &sessions[session_count];
    snprintf(s->id, sizeof(s->id), "sess_%02d", session_count);
    snprintf(s->title, sizeof(s->title), "Chat %d", session_count + 1);
    s->msg_count = 0;
    session_count++;
    current_session_idx = session_count - 1;
    if (session_indicator) {
        lv_obj_clean(session_indicator);
        for (int i = 0; i < session_count; i++) {
            lv_obj_t *dot = lv_obj_create(session_indicator);
            lv_obj_set_size(dot, 12, 12);
            lv_obj_set_style_radius(dot, 6, LV_PART_MAIN);
            lv_obj_set_style_bg_color(dot, (i == current_session_idx) ? lv_color_hex(0x4A90D9) : lv_color_hex(0x444455), LV_PART_MAIN);
        }
    }
    if (msg_container) {
        lv_obj_clean(msg_container);
        lv_obj_scroll_to_y(msg_container, 0, LV_ANIM_OFF);
    }
}

static void switch_session(int delta)
{
    if (session_count == 0) return;
    int new_idx = current_session_idx + delta;
    if (new_idx < 0) new_idx = session_count - 1;
    if (new_idx >= session_count) new_idx = 0;
    current_session_idx = new_idx;
    if (session_indicator) {
        lv_obj_clean(session_indicator);
        for (int i = 0; i < session_count; i++) {
            lv_obj_t *dot = lv_obj_create(session_indicator);
            lv_obj_set_size(dot, 12, 12);
            lv_obj_set_style_radius(dot, 6, LV_PART_MAIN);
            lv_obj_set_style_bg_color(dot, (i == current_session_idx) ? lv_color_hex(0x4A90D9) : lv_color_hex(0x444455), LV_PART_MAIN);
        }
    }
    if (msg_container) {
        lv_obj_clean(msg_container);
        session_t *s = &sessions[current_session_idx];
        int y = 10;
        for (int i = 0; i < s->msg_count; i++) {
            message_t *m = &s->messages[i];
            lv_obj_t *bubble = lv_obj_create(msg_container);
            lv_obj_set_size(bubble, LCD_HRES - 40, LV_SIZE_CONTENT);
            lv_obj_set_pos(bubble, 20, y);
            lv_obj_set_style_radius(bubble, 12, LV_PART_MAIN);
            lv_obj_set_style_bg_color(bubble, (m->type == MSG_USER) ? lv_color_hex(0x4A90D9) : lv_color_hex(0x3A3A4A), LV_PART_MAIN);
            lv_obj_set_style_border_width(bubble, 0, LV_PART_MAIN);
            lv_obj_t *lbl = lv_label_create(bubble);
            lv_label_set_text(lbl, m->content);
            lv_obj_set_style_text_color(lbl, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
            lv_obj_set_width(lbl, LCD_HRES - 60);
            lv_label_set_long_mode(lbl, LV_LABEL_LONG_WRAP);
            lv_obj_set_pos(lbl, 10, 8);
            lv_obj_update_layout(lbl);
            y += lv_obj_get_height(lbl) + 24;
        }
        lv_obj_scroll_to_y(msg_container, y, LV_ANIM_OFF);
    }
}

static void add_message(const char *text, msg_type_t type)
{
    session_t *s = &sessions[current_session_idx];
    if (s->msg_count >= MAX_MESSAGES) {
        for (int i = 0; i < s->msg_count - 1; i++) s->messages[i] = s->messages[i + 1];
        s->msg_count--;
    }
    message_t *m = &s->messages[s->msg_count];
    strncpy(m->content, text, sizeof(m->content) - 1);
    m->type = type;
    s->msg_count++;
    
    if (msg_container) {
        lv_obj_t *bubble = lv_obj_create(msg_container);
        lv_obj_set_size(bubble, LCD_HRES - 40, 50);
        lv_obj_set_style_radius(bubble, 12, LV_PART_MAIN);
        lv_obj_set_style_bg_color(bubble, (type == MSG_USER) ? lv_color_hex(0x4A90D9) : lv_color_hex(0x3A3A4A), LV_PART_MAIN);
        lv_obj_set_style_border_width(bubble, 0, LV_PART_MAIN);
        lv_obj_t *lbl = lv_label_create(bubble);
        lv_label_set_text(lbl, text);
        lv_obj_set_style_text_color(lbl, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
        lv_obj_set_width(lbl, LCD_HRES - 60);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_WRAP);
        lv_obj_set_pos(lbl, 10, 8);
        lv_obj_scroll_to_y(msg_container, 9999, LV_ANIM_OFF);
    }
}

static void create_main_ui(void)
{
    lv_obj_t *scr = lv_scr_act();
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x1A1A2E), LV_PART_MAIN);
    
    lv_obj_t *status_bar = lv_obj_create(scr);
    lv_obj_set_size(status_bar, LCD_HRES, 24);
    lv_obj_set_pos(status_bar, 0, 0);
    lv_obj_set_style_bg_color(status_bar, lv_color_hex(0x0D0D1A), LV_PART_MAIN);
    lv_obj_set_flex_flow(status_bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(status_bar, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    
    lv_obj_t *time_lbl = lv_label_create(status_bar);
    lv_label_set_text(time_lbl, "12:00");
    lv_obj_set_style_text_color(time_lbl, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
    
    lv_obj_t *wifi_lbl = lv_label_create(status_bar);
    lv_label_set_text(wifi_lbl, LV_SYMBOL_WIFI);
    lv_obj_set_style_text_color(wifi_lbl, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
    
    session_indicator = lv_obj_create(scr);
    lv_obj_set_size(session_indicator, LCD_HRES, 30);
    lv_obj_set_pos(session_indicator, 0, LCD_VRES - 86);
    lv_obj_set_style_bg_color(session_indicator, lv_color_hex(0x0D0D1A), LV_PART_MAIN);
    lv_obj_set_flex_flow(session_indicator, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(session_indicator, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    
    msg_container = lv_obj_create(scr);
    lv_obj_set_size(msg_container, LCD_HRES, LCD_VRES - 140);
    lv_obj_set_pos(msg_container, 0, 24);
    lv_obj_set_style_bg_color(msg_container, lv_color_hex(0x1A1A2E), LV_PART_MAIN);
    lv_obj_set_scrollbar_mode(msg_container, LV_SCROLLBAR_MODE_OFF);
    
    lv_obj_t *bottom = lv_obj_create(scr);
    lv_obj_set_size(bottom, LCD_HRES, 56);
    lv_obj_set_pos(bottom, 0, LCD_VRES - 56);
    lv_obj_set_style_bg_color(bottom, lv_color_hex(0x0D0D1A), LV_PART_MAIN);
    lv_obj_set_flex_flow(bottom, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bottom, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    
    record_btn = lv_btn_create(bottom);
    lv_obj_set_size(record_btn, 120, 40);
    lv_obj_set_style_bg_color(record_btn, lv_color_hex(0x4A90D9), LV_PART_MAIN);
    lv_obj_set_style_radius(record_btn, 20, LV_PART_MAIN);
    lv_obj_t *btn_lbl = lv_label_create(record_btn);
    lv_label_set_text(btn_lbl, "Hold to Talk");
    lv_obj_set_style_text_color(btn_lbl, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
    lv_obj_center(btn_lbl);
    
    create_new_session();
}

static int last_touch_x = 0;
static void touch_event_handler(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        lv_point_t p; lv_indev_get_point(lv_event_get_indev(e), &p);
        last_touch_x = p.x;
    } else if (code == LV_EVENT_RELEASED) {
        lv_point_t p; lv_indev_get_point(lv_event_get_indev(e), &p);
        int delta = p.x - last_touch_x;
        if (delta > 50) switch_session(-1);
        else if (delta < -50) switch_session(1);
    }
}

// HTTP 任务状态轮询
static const char* TASK_STATES[] = {
    "analyzing", "planning", "executing", "executing", "summarizing", "done"
};
static const char* TASK_MESSAGES[] = {
    "Step 1/5: Analyzing...",
    "Step 2/5: Planning...",
    "Step 3/5: Executing...",
    "Step 4/5: Verifying...",
    "Step 5/5: Summarizing...",
    "Done!"
};

static void show_task_progress(int progress, const char *status)
{
    if (!task_panel) return;
    lv_obj_clear_flag(task_panel, LV_OBJ_FLAG_HIDDEN);
    if (task_status_label) lv_label_set_text(task_status_label, status);
    if (task_progress_bar) lv_bar_set_value(task_progress_bar, progress, LV_ANIM_ON);
}

static void http_task(void *pvParameters)
{
    const char *message = (const char *)pvParameters;
    
    ESP_LOGI(TAG, "HTTP task started, message: %s", message);
    
    char url[128];
    snprintf(url, sizeof(url), "http://%s:%d/api/chat", SERVER_HOST, SERVER_PORT);
    ESP_LOGI(TAG, "HTTP URL: %s", url);
    
    char post_data[256];
    snprintf(post_data, sizeof(post_data), "{\"message\":\"%s\",\"session_id\":\"sess_00\"}", message);
    
    esp_http_client_config_t config = {
        .url = url,
        .timeout_ms = 15000,
    };
    
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) {
        ESP_LOGE(TAG, "HTTP client init failed");
        if (lvgl_port_lock(0)) {
            add_message("HTTP init failed!", MSG_AI);
            task_in_progress = false;
            lvgl_port_unlock();
        }
        vTaskDelete(NULL);
        return;
    }
    
    esp_http_client_set_method(client, HTTP_METHOD_POST);
    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_post_field(client, post_data, strlen(post_data));
    
    ESP_LOGI(TAG, "Performing HTTP request...");
    esp_err_t err = esp_http_client_perform(client);
    
    if (err == ESP_OK) {
        int status = esp_http_client_get_status_code(client);
        int content_length = esp_http_client_get_content_length(client);
        ESP_LOGI(TAG, "HTTP POST Status: %d, Content-Length: %d", status, content_length);
        
        if (status == 200) {
            char buffer[512] = {0};
            int read_len = esp_http_client_read_response(client, buffer, sizeof(buffer) - 1);
            if (read_len > 0) {
                ESP_LOGI(TAG, "HTTP Response: %s", buffer);
            }
            
            for (int i = 0; i < 6; i++) {
                if (lvgl_port_lock(0)) {
                    show_task_progress((i + 1) * 16, TASK_MESSAGES[i]);
                    lvgl_port_unlock();
                }
                vTaskDelay(pdMS_TO_TICKS(800));
            }
            
            if (lvgl_port_lock(0)) {
                add_message("Task completed!", MSG_AI);
                lv_obj_add_flag(task_panel, LV_OBJ_FLAG_HIDDEN);
                task_in_progress = false;
                lvgl_port_unlock();
            }
        } else {
            ESP_LOGE(TAG, "HTTP POST failed: %d", status);
            if (lvgl_port_lock(0)) {
                add_message("Server error!", MSG_AI);
                task_in_progress = false;
                lvgl_port_unlock();
            }
        }
    } else {
        ESP_LOGE(TAG, "HTTP POST failed: %s", esp_err_to_name(err));
        if (lvgl_port_lock(0)) {
            char err_msg[64];
            snprintf(err_msg, sizeof(err_msg), "HTTP error: %d", err);
            add_message(err_msg, MSG_AI);
            task_in_progress = false;
            lvgl_port_unlock();
        }
    }
    
    esp_http_client_cleanup(client);
    vTaskDelete(NULL);
}

static void record_btn_handler(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        add_message("Recording...", MSG_USER);
    } else if (code == LV_EVENT_RELEASED) {
        if (task_in_progress) {
            add_message("Task in progress...", MSG_AI);
            return;
        }
        task_in_progress = true;
        add_message("Sending...", MSG_USER);
        xTaskCreate(http_task, "http_task", 4096, (void*)"help", 3, NULL);
    }
}

static void init_hardware(void)
{
    ESP_LOGI(TAG, "Init hardware...");
    bsp_pwr_init();
    bsp_display_brightness_init();
    bsp_display_set_brightness(100);
    i2c_bus_handle = bsp_i2c_init();
    bsp_display_init(&io_handle, &panel_handle, LCD_HRES * 50);
    bsp_touch_init(&touch_handle, i2c_bus_handle, LCD_HRES, LCD_VRES, 0, NULL);
    ESP_LOGI(TAG, "Hardware init done");
}

static void init_lvgl(void)
{
    ESP_LOGI(TAG, "Init LVGL...");
    const lvgl_port_cfg_t cfg = {
        .task_priority = 4, .task_stack = 1024 * 10, .task_affinity = -1,
        .task_max_sleep_ms = 500, .timer_period_ms = 5
    };
    ESP_ERROR_CHECK(lvgl_port_init(&cfg));
    
    lvgl_port_display_cfg_t disp_cfg = {
        .io_handle = io_handle, .panel_handle = panel_handle,
        .buffer_size = LCD_HRES * 50, .double_buffer = 1,
        .hres = LCD_HRES, .vres = LCD_VRES, .monochrome = false,
        .rotation = {.swap_xy = false, .mirror_x = false, .mirror_y = false},
        .flags = {.buff_dma = 1, .swap_bytes = 1}
    };
    ESP_ERROR_CHECK(esp_lcd_panel_set_gap(panel_handle, 0, 20));
    lvgl_disp = lvgl_port_add_disp(&disp_cfg);
    
    lvgl_port_lock(0);
    lvgl_touch_indev = lv_indev_create();
    lv_indev_set_type(lvgl_touch_indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(lvgl_touch_indev, lvgl_port_touchpad_read);
    lv_indev_set_disp(lvgl_touch_indev, lvgl_disp);
    lv_indev_set_driver_data(lvgl_touch_indev, touch_handle);
    lvgl_port_unlock();
    ESP_LOGI(TAG, "LVGL init done");
}

static void wifi_handler(void* arg, esp_event_base_t base, int32_t id, void* data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) esp_wifi_connect();
    else if (id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = (ip_event_got_ip_t*)data;
        ESP_LOGI(TAG, "WiFi connected! IP: " IPSTR, IP2STR(&e->ip_info.ip));
    }
}

static void init_wifi(void)
{
    ESP_LOGI(TAG, "Init WiFi...");
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_handler, NULL, NULL));
    wifi_config_t wifi_cfg = {0};
    strcpy((char*)wifi_cfg.sta.ssid, WIFI_SSID);
    strcpy((char*)wifi_cfg.sta.password, WIFI_PASS);
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg));
    ESP_ERROR_CHECK(esp_wifi_start());
}

void app_main(void)
{
    ESP_LOGI(TAG, "=== AI Companion Starting ===");
    ESP_ERROR_CHECK(nvs_flash_init());
    init_hardware();
    init_lvgl();
    
    // Create UI inside lvgl_port_lock
    if (lvgl_port_lock(0)) {
        create_main_ui();
        lv_obj_add_event_cb(lv_scr_act(), touch_event_handler, LV_EVENT_ALL, NULL);
        lv_obj_add_event_cb(record_btn, record_btn_handler, LV_EVENT_ALL, NULL);
        lvgl_port_unlock();
    }
    
    init_wifi();
    ESP_LOGI(TAG, "=== AI Companion Ready ===");
    
    while (1) vTaskDelay(pdMS_TO_TICKS(100));
}
