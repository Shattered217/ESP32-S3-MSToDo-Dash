#include <stdio.h>
#include <time.h>
#include <sys/time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_lcd_panel_ops.h"
#include "esp_sntp.h"
#include "Vernon_ST7789T/Vernon_ST7789T.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "driver/ledc.h"
#include "nvs_flash.h"
#include "lvgl_driver.h"
#include "wifi_manager.h"
#include "todo_client.h"
#include "todo_ui.h"
#include "todo_backend_http.h"
#include "todo_backend_mqtt.h"

static const char *TAG = "TODO_APP";

/* ─────────────────────────────────────── LCD 引脚 ─── */

#define LCD_H_RES           240
#define LCD_V_RES           320
#define LCD_PIN_NUM_MOSI    45
#define LCD_PIN_NUM_CLK     40
#define LCD_PIN_NUM_CS      42
#define LCD_PIN_NUM_DC      41
#define LCD_PIN_NUM_RST     39
#define LCD_PIN_BL          5
#define LCD_SPI_HOST        SPI2_HOST
#define LCD_PIXEL_CLOCK_HZ  (40 * 1000 * 1000)
#define LCD_CMD_BITS        8
#define LCD_PARAM_BITS      8

esp_lcd_panel_handle_t panel_handle = NULL;

/* ─────────────────────────────────────── LCD ─── */

static void lcd_backlight_init(void)
{
    ledc_timer_config_t ledc_timer = {
        .speed_mode      = LEDC_LOW_SPEED_MODE,
        .timer_num       = LEDC_TIMER_0,
        .duty_resolution = LEDC_TIMER_8_BIT,
        .freq_hz         = 5000,
        .clk_cfg         = LEDC_AUTO_CLK
    };
    ESP_ERROR_CHECK(ledc_timer_config(&ledc_timer));

    ledc_channel_config_t ledc_channel = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel    = LEDC_CHANNEL_0,
        .timer_sel  = LEDC_TIMER_0,
        .intr_type  = LEDC_INTR_DISABLE,
        .gpio_num   = LCD_PIN_BL,
        .duty       = 0,
        .hpoint     = 0
    };
    ESP_ERROR_CHECK(ledc_channel_config(&ledc_channel));
}

static void lcd_backlight_on(void)
{
    ESP_ERROR_CHECK(ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 255));
    ESP_ERROR_CHECK(ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0));
}

static void lcd_init(void)
{
    ESP_LOGI(TAG, "初始化 LCD");

    spi_bus_config_t buscfg = {
        .mosi_io_num     = LCD_PIN_NUM_MOSI,
        .miso_io_num     = -1,
        .sclk_io_num     = LCD_PIN_NUM_CLK,
        .quadwp_io_num   = -1,
        .quadhd_io_num   = -1,
        .max_transfer_sz = LCD_H_RES * LCD_V_RES * sizeof(uint16_t),
    };
    ESP_ERROR_CHECK(spi_bus_initialize(LCD_SPI_HOST, &buscfg, SPI_DMA_CH_AUTO));

    esp_lcd_panel_io_handle_t io_handle = NULL;
    esp_lcd_panel_io_spi_config_t io_config = {
        .dc_gpio_num         = LCD_PIN_NUM_DC,
        .cs_gpio_num         = LCD_PIN_NUM_CS,
        .pclk_hz             = LCD_PIXEL_CLOCK_HZ,
        .lcd_cmd_bits        = LCD_CMD_BITS,
        .lcd_param_bits      = LCD_PARAM_BITS,
        .spi_mode            = 0,
        .trans_queue_depth   = 10,
        .on_color_trans_done = example_notify_lvgl_flush_ready,
        .user_ctx            = &disp_drv,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(
        (esp_lcd_spi_bus_handle_t)LCD_SPI_HOST, &io_config, &io_handle));

    esp_lcd_panel_dev_st7789t_config_t panel_config = {
        .reset_gpio_num = LCD_PIN_NUM_RST,
        .rgb_endian     = LCD_RGB_ENDIAN_BGR,
        .bits_per_pixel = 16,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789t(io_handle, &panel_config, &panel_handle));

    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel_handle));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel_handle));
    ESP_ERROR_CHECK(esp_lcd_panel_mirror(panel_handle, true, false));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel_handle, true));
    lcd_backlight_init();
    ESP_LOGI(TAG, "LCD 初始化完成");
}

/* ─────────────────────────────────────── 应用入口 ─── */

void app_main(void)
{
    ESP_LOGI(TAG, "================================================");
    ESP_LOGI(TAG, "  ESP32-S3 MSToDo Dashboard 启动");
#ifdef CONFIG_TODO_MODE_HTTP
    ESP_LOGI(TAG, "  模式       : HTTP（ESP32 主动拉取）");
    ESP_LOGI(TAG, "  bridge URL : %s", CONFIG_TODO_BRIDGE_URL);
    ESP_LOGI(TAG, "  刷新间隔   : %ds", CONFIG_TODO_HTTP_REFRESH_INTERVAL_S);
#else
    ESP_LOGI(TAG, "  模式       : MQTT（broker: %s）", CONFIG_TODO_MQTT_BROKER_URI);
#endif
    ESP_LOGI(TAG, "  device_id  : %s", CONFIG_TODO_DEVICE_ID);
    ESP_LOGI(TAG, "================================================");

    /* NVS */
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES ||
        ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    /* LCD + LVGL */
    lcd_init();
    LVGL_Init();

    /* UI：先显示加载中 */
    todo_ui_init();
    todo_ui_show_loading(true);
    vTaskDelay(pdMS_TO_TICKS(50));
    lv_timer_handler();
    lcd_backlight_on();

    /* WiFi */
    ESP_LOGI(TAG, "连接 WiFi...");
    ret = wifi_init_sta();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "WiFi 连接失败！");
        todo_ui_show_wifi_status(false, NULL);
        todo_ui_show_loading(false);
        while (1) {
            lv_timer_handler();
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }

    char ip_str[16] = {0};
    if (wifi_get_ip_string(ip_str, sizeof(ip_str)) == ESP_OK) {
        ESP_LOGI(TAG, "本机 IP: %s", ip_str);
        todo_ui_show_wifi_status(true, ip_str);
    } else {
        todo_ui_show_wifi_status(true, NULL);
    }

    /* SNTP */
    ESP_LOGI(TAG, "初始化 SNTP...");
    esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "pool.ntp.org");
    esp_sntp_setservername(1, "cn.pool.ntp.org");
    esp_sntp_init();
    setenv("TZ", "CST-8", 1);
    tzset();

    for (int retry = 0; retry < 30; retry++) {
        if (esp_sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED) {
            time_t now;
            struct tm tm_info;
            time(&now);
            localtime_r(&now, &tm_info);
            ESP_LOGI(TAG, "时间同步: %04d-%02d-%02d %02d:%02d:%02d",
                     tm_info.tm_year + 1900, tm_info.tm_mon + 1, tm_info.tm_mday,
                     tm_info.tm_hour, tm_info.tm_min, tm_info.tm_sec);
            break;
        }
        if (retry % 5 == 0) {
            ESP_LOGI(TAG, "等待 SNTP 同步... (%d/30s)", retry + 1);
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }

    /* ── 启动后端 ──
     * HTTP: 创建后台轮询任务，立即触发首次快照拉取（异步，不阻塞 app_main）
     * MQTT: 连接 broker，订阅 tasks topic，快照由事件回调推入队列
     */
#ifdef CONFIG_TODO_MODE_HTTP
    ESP_ERROR_CHECK(todo_backend_http_init());
#else
    ESP_ERROR_CHECK(todo_backend_mqtt_init());
#endif

    ESP_LOGI(TAG, "后端已就绪，等待首条快照...");

    /* ─────────── 主循环 ─────────── */
    static todo_list_t todo_list;
    memset(&todo_list, 0, sizeof(todo_list));

    while (1) {
        lv_timer_handler();

        /*
         * 后端（HTTP 轮询任务 / MQTT 事件回调）将解析好的快照
         * 放入 todo_client 内部队列，此处取出并刷新 UI。
         * 整个过程不阻塞 LVGL 渲染。
         */
        if (todo_client_take_snapshot_update(&todo_list)) {
            ESP_LOGI(TAG, "快照更新，%d 条任务", todo_list.count);
            todo_ui_update(&todo_list);
            todo_ui_show_loading(false);
        }

        /* 手动刷新（点击顶栏）*/
        if (todo_ui_take_refresh_request()) {
#ifdef CONFIG_TODO_MODE_HTTP
            /*
             * HTTP 模式：通知后台轮询任务立即拉取一次。
             * 调用立即返回，不阻塞 UI；快照到达后通过上面的
             * todo_client_take_snapshot_update() 刷新界面。
             */
            ESP_LOGI(TAG, "手动刷新：触发快照拉取");
            todo_ui_show_loading(true);
            lv_timer_handler();
            todo_backend_http_trigger_fetch();
#else
            /*
             * MQTT 模式：快照由 broker retained 消息驱动，
             * 无法主动拉取，手动刷新仅重渲染当前缓存。
             */
            if (todo_list.count > 0) {
                ESP_LOGI(TAG, "手动刷新：重渲染当前快照（MQTT 模式）");
                todo_ui_update(&todo_list);
                todo_ui_show_loading(false);
            } else {
                ESP_LOGI(TAG, "手动刷新：尚未收到快照，等待 broker 推送");
            }
#endif
        }

        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
