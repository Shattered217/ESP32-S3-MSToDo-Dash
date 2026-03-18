/**
 * @file todo_backend_mqtt.c
 * @brief MQTT 模式后端实现
 *
 * 仅在 CONFIG_TODO_MODE_MQTT=y 时编译有效代码；
 * 其余模式下提供空桩函数。
 */

#include "todo_backend_mqtt.h"

#ifdef CONFIG_TODO_MODE_MQTT

#include "todo_client.h"
#include "todo_snapshot_parser.h"
#include "mqtt_client.h"
#include "esp_log.h"
#include "cJSON.h"
#include <string.h>
#include <stdlib.h>

static const char *TAG = "backend_mqtt";

/* Topic 定义（编译期字符串拼接） */
#define TOPIC_PREFIX  "mstodo/" CONFIG_TODO_DEVICE_ID
#define TOPIC_TASKS   TOPIC_PREFIX "/tasks"
#define TOPIC_CMD     TOPIC_PREFIX "/cmd"
#define TOPIC_ACK     TOPIC_PREFIX "/ack"

static esp_mqtt_client_handle_t s_client = NULL;

/* ────────── MQTT 大消息分片重组缓冲 ──────────
 * ESP-IDF MQTT 客户端对超过内部缓冲区的消息会分成多次
 * MQTT_EVENT_DATA 事件投递：
 *   ev->current_data_offset == 0          → 第一片（含 topic）
 *   ev->current_data_offset + data_len
 *     >= ev->total_data_len               → 最后一片
 * 需要先把所有分片拼完整，再送给 snapshot_parser。
 */
static char *s_rx_buf       = NULL;   /* 重组用堆缓冲 */
static int   s_rx_total     = 0;      /* 完整消息字节数 */
static int   s_rx_written   = 0;      /* 已写入字节数 */
static bool  s_rx_is_tasks  = false;  /* 当前消息是否为 tasks topic */

/* ─────────────────────────────── cmd 发布 ─── */

static esp_err_t mqtt_send_cmd(const char *todo_id,
                                const char *list_id,
                                bool completed)
{
    if (!s_client) {
        ESP_LOGE(TAG, "MQTT client 未初始化");
        return ESP_ERR_INVALID_STATE;
    }

    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "op",      "set_completed");
    cJSON_AddStringToObject(root, "task_id", todo_id);
    cJSON_AddStringToObject(root, "list_id", list_id);
    cJSON_AddBoolToObject  (root, "completed", completed);
    char *json_str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);

    if (!json_str) {
        ESP_LOGE(TAG, "cJSON 序列化失败");
        return ESP_FAIL;
    }

    int msg_id = esp_mqtt_client_publish(s_client, TOPIC_CMD,
                                         json_str, 0,
                                         /*qos=*/1, /*retain=*/0);
    free(json_str);

    if (msg_id < 0) {
        ESP_LOGE(TAG, "MQTT publish 失败（topic: %s）", TOPIC_CMD);
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "cmd 已发布 → %s (msg_id=%d)", TOPIC_CMD, msg_id);
    return ESP_OK;
}

/* ─────────────────────────────── 事件处理 ─── */

static void mqtt_event_handler(void *arg,
                                esp_event_base_t event_base,
                                int32_t event_id,
                                void *event_data)
{
    esp_mqtt_event_handle_t ev = (esp_mqtt_event_handle_t)event_data;

    switch ((esp_mqtt_event_id_t)event_id) {

    case MQTT_EVENT_CONNECTED:
        ESP_LOGI(TAG, "MQTT 已连接");
        /* 订阅快照（QoS 1, retained）*/
        esp_mqtt_client_subscribe(s_client, TOPIC_TASKS, 1);
        /* 订阅 ack（QoS 0，可选）*/
        esp_mqtt_client_subscribe(s_client, TOPIC_ACK, 0);
        ESP_LOGI(TAG, "已订阅: %s, %s", TOPIC_TASKS, TOPIC_ACK);
        break;

    case MQTT_EVENT_DISCONNECTED:
        ESP_LOGW(TAG, "MQTT 连接断开，ESP-IDF 将自动重连...");
        break;

    case MQTT_EVENT_SUBSCRIBED:
        ESP_LOGI(TAG, "订阅确认 msg_id=%d", ev->msg_id);
        break;

    case MQTT_EVENT_DATA:
        if (!ev->data || ev->data_len == 0) {
            break;
        }

        /* ── 新消息开始（第一片）：识别 topic 并分配重组缓冲 ── */
        if (ev->current_data_offset == 0) {
            /* 释放上次可能遗留的缓冲 */
            if (s_rx_buf) {
                free(s_rx_buf);
                s_rx_buf = NULL;
            }

            s_rx_is_tasks = (ev->topic != NULL &&
                             (size_t)ev->topic_len == strlen(TOPIC_TASKS) &&
                             strncmp(ev->topic, TOPIC_TASKS, ev->topic_len) == 0);

            if (!s_rx_is_tasks) {
                /* ack topic：直接打日志（通常很短，不分片） */
                if (ev->topic &&
                    (size_t)ev->topic_len == strlen(TOPIC_ACK) &&
                    strncmp(ev->topic, TOPIC_ACK, ev->topic_len) == 0) {
                    ESP_LOGI(TAG, "收到 ack（%.*s）", ev->data_len, ev->data);
                }
                break;
            }

            s_rx_total   = ev->total_data_len;
            s_rx_written = 0;
            s_rx_buf     = malloc(s_rx_total + 1);
            if (!s_rx_buf) {
                ESP_LOGE(TAG, "重组缓冲分配失败（需要 %d 字节），丢弃快照",
                         s_rx_total + 1);
                s_rx_total = 0;
                break;
            }
            ESP_LOGI(TAG, "开始接收快照（共 %d 字节）", s_rx_total);
        }

        /* ── 追加当前分片 ── */
        if (s_rx_buf && s_rx_is_tasks) {
            int space = s_rx_total - s_rx_written;
            int copy  = (ev->data_len < space) ? ev->data_len : space;
            memcpy(s_rx_buf + s_rx_written, ev->data, copy);
            s_rx_written += copy;

            /* ── 所有分片已收齐 → 解析 ── */
            if (s_rx_written >= s_rx_total) {
                s_rx_buf[s_rx_written] = '\0';
                ESP_LOGI(TAG, "快照接收完成（%d 字节），开始解析", s_rx_written);

                todo_list_t *list = malloc(sizeof(todo_list_t));
                if (list) {
                    if (todo_snapshot_parse(s_rx_buf, list) == ESP_OK) {
                        todo_client_post_snapshot_update(list);
                    } else {
                        ESP_LOGE(TAG, "快照解析失败");
                    }
                    free(list);
                } else {
                    ESP_LOGE(TAG, "内存不足，丢弃快照");
                }

                free(s_rx_buf);
                s_rx_buf     = NULL;
                s_rx_total   = 0;
                s_rx_written = 0;
            }
        }
        break;

    case MQTT_EVENT_ERROR:
        if (ev->error_handle) {
            ESP_LOGE(TAG, "MQTT 错误: type=%d",
                     ev->error_handle->error_type);
        }
        break;

    default:
        break;
    }
}

/* ─────────────────────────────── 初始化 / 反初始化 ─── */

esp_err_t todo_backend_mqtt_init(void)
{
    ESP_LOGI(TAG, "启动 MQTT 后端");
    ESP_LOGI(TAG, "  broker    : %s", CONFIG_TODO_MQTT_BROKER_URI);
    ESP_LOGI(TAG, "  device_id : %s", CONFIG_TODO_DEVICE_ID);
    ESP_LOGI(TAG, "  subscribe : %s", TOPIC_TASKS);
    ESP_LOGI(TAG, "  publish   : %s", TOPIC_CMD);

    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri = CONFIG_TODO_MQTT_BROKER_URI,

        /* 用户名：空字符串时传 NULL（不进行认证） */
        .credentials.username =
            (CONFIG_TODO_MQTT_USERNAME[0] != '\0')
                ? CONFIG_TODO_MQTT_USERNAME
                : NULL,
        .credentials.authentication.password =
            (CONFIG_TODO_MQTT_PASSWORD[0] != '\0')
                ? CONFIG_TODO_MQTT_PASSWORD
                : NULL,

        .session.keepalive            = 30,
        .network.reconnect_timeout_ms = 5000,
        .network.timeout_ms           = 10000,
    };

    s_client = esp_mqtt_client_init(&mqtt_cfg);
    if (!s_client) {
        ESP_LOGE(TAG, "MQTT client 初始化失败");
        return ESP_FAIL;
    }

    ESP_ERROR_CHECK(esp_mqtt_client_register_event(
        s_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL));

    ESP_ERROR_CHECK(esp_mqtt_client_start(s_client));

    /* 注册 mqtt_send_cmd 为活跃后端 */
    todo_client_register_backend(mqtt_send_cmd);

    ESP_LOGI(TAG, "MQTT 后端已启动，等待 broker 连接...");
    return ESP_OK;
}

void todo_backend_mqtt_deinit(void)
{
    if (s_client) {
        esp_mqtt_client_stop(s_client);
        esp_mqtt_client_destroy(s_client);
        s_client = NULL;
    }
}

#else /* !CONFIG_TODO_MODE_MQTT — 空桩 */

esp_err_t todo_backend_mqtt_init(void)  { return ESP_ERR_NOT_SUPPORTED; }
void      todo_backend_mqtt_deinit(void) {}

#endif /* CONFIG_TODO_MODE_MQTT */
