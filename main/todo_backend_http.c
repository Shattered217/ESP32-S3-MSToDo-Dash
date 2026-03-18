/**
 * @file todo_backend_http.c
 * @brief HTTP 模式后端实现（ESP32 主动拉取快照）
 *
 * 仅在 CONFIG_TODO_MODE_HTTP=y 时编译有效代码；
 * 其余模式下提供空桩函数，保持链接兼容。
 */

#include "todo_backend_http.h"

#ifdef CONFIG_TODO_MODE_HTTP

#include "todo_client.h"
#include "todo_snapshot_parser.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "cJSON.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <string.h>
#include <stdlib.h>

static const char *TAG = "backend_http";

/* 快照响应体最大缓冲（字节）*/
#define FETCH_BUF_SIZE  8192
static SemaphoreHandle_t s_refresh_sem = NULL;

/* ──────────────────────────────── HTTP 响应收集 ─── */

typedef struct {
    char *buf;
    int   len;
    int   max_len;
} http_resp_t;

static esp_err_t http_event_handler(esp_http_client_event_t *evt)
{
    if (evt->event_id != HTTP_EVENT_ON_DATA) {
        return ESP_OK;
    }
    http_resp_t *resp = (http_resp_t *)evt->user_data;
    if (!resp || evt->data_len <= 0) {
        return ESP_OK;
    }
    int avail = resp->max_len - resp->len;
    if (avail > 0) {
        int copy = (evt->data_len < avail) ? evt->data_len : avail;
        memcpy(resp->buf + resp->len, evt->data, copy);
        resp->len += copy;
    }
    return ESP_OK;
}

/* ──────────────────────────────── 主动拉取快照 ─── */

/**
 * GET <BRIDGE_URL>/api/snapshot?device_id=<id>&limit=<MAX_TODOS>
 * 解析 tasks[] 数组并通过 todo_client_post_snapshot_update() 更新 UI。
 */
static esp_err_t do_fetch_snapshot(void)
{
    char url[256];
    snprintf(url, sizeof(url),
             "%s/api/snapshot?device_id=%s&limit=%d",
             CONFIG_TODO_BRIDGE_URL, CONFIG_TODO_DEVICE_ID, MAX_TODOS);

    ESP_LOGI(TAG, "GET %s", url);

    char *buf = malloc(FETCH_BUF_SIZE);
    if (!buf) {
        ESP_LOGE(TAG, "内存分配失败（FETCH_BUF）");
        return ESP_ERR_NO_MEM;
    }

    http_resp_t resp = { .buf = buf, .len = 0, .max_len = FETCH_BUF_SIZE - 1 };

    esp_http_client_config_t cfg = {
        .url           = url,
        .method        = HTTP_METHOD_GET,
        .event_handler = http_event_handler,
        .user_data     = &resp,
        .timeout_ms    = 8000,
    };

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    esp_err_t err = esp_http_client_perform(client);

    if (err == ESP_OK) {
        int status = esp_http_client_get_status_code(client);
        if (status == 200) {
            buf[resp.len] = '\0';

            todo_list_t *list = malloc(sizeof(todo_list_t));
            if (list) {
                if (todo_snapshot_parse(buf, list) == ESP_OK) {
                    todo_client_post_snapshot_update(list);
                    ESP_LOGI(TAG, "快照已入队（%d 条任务）", list->count);
                } else {
                    ESP_LOGE(TAG, "快照 JSON 解析失败");
                    err = ESP_FAIL;
                }
                free(list);
            } else {
                ESP_LOGE(TAG, "内存分配失败（todo_list）");
                err = ESP_ERR_NO_MEM;
            }
        } else {
            ESP_LOGW(TAG, "GET snapshot 返回 HTTP %d", status);
            err = ESP_FAIL;
        }
    } else {
        ESP_LOGE(TAG, "GET snapshot 请求失败: %s", esp_err_to_name(err));
    }

    esp_http_client_cleanup(client);
    free(buf);
    return err;
}

/* ──────────────────────────────── 后台轮询任务 ─── */

/**
 * 等待 s_refresh_sem 或定时超时，均触发一次快照拉取。
 * xSemaphoreGive(s_refresh_sem) 可立即唤醒任务（用于手动刷新/启动首次拉取）。
 */
static void http_poll_task(void *arg)
{
    while (1) {
        xSemaphoreTake(s_refresh_sem,
                       pdMS_TO_TICKS((uint32_t)CONFIG_TODO_HTTP_REFRESH_INTERVAL_S * 1000U));
        do_fetch_snapshot();
    }
}

/* ──────────────────────────────── cmd 发送 ─── */

/**
 * POST <BRIDGE_URL>/api/cmd
 * body: {"op":"set_completed","task_id":"...","list_id":"...","completed":true/false}
 * 失败时最多重试一次。
 */
static esp_err_t http_send_cmd(const char *todo_id,
                                const char *list_id,
                                bool completed)
{
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "op",        "set_completed");
    cJSON_AddStringToObject(root, "task_id",   todo_id);
    cJSON_AddStringToObject(root, "list_id",   list_id);
    cJSON_AddBoolToObject  (root, "completed", completed);
    char *json_str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);

    if (!json_str) {
        ESP_LOGE(TAG, "cJSON 序列化失败");
        return ESP_FAIL;
    }

    char url[256];
    snprintf(url, sizeof(url), "%s/api/cmd", CONFIG_TODO_BRIDGE_URL);
    ESP_LOGI(TAG, "POST %s  body=%s", url, json_str);

    esp_err_t final_err = ESP_FAIL;
    for (int attempt = 0; attempt < 2; attempt++) {
        esp_http_client_config_t cfg = {
            .url        = url,
            .method     = HTTP_METHOD_POST,
            .timeout_ms = 5000,
        };
        esp_http_client_handle_t client = esp_http_client_init(&cfg);
        esp_http_client_set_header(client, "Content-Type", "application/json");
        esp_http_client_set_post_field(client, json_str, strlen(json_str));

        esp_err_t err = esp_http_client_perform(client);
        if (err == ESP_OK) {
            int status = esp_http_client_get_status_code(client);
            if (status == 200 || status == 204) {
                ESP_LOGI(TAG, "cmd 已确认 (HTTP %d)", status);
                final_err = ESP_OK;
                esp_http_client_cleanup(client);
                break;
            }
            ESP_LOGW(TAG, "cmd 返回 HTTP %d (第 %d 次)", status, attempt + 1);
        } else {
            ESP_LOGW(TAG, "cmd 请求失败: %s (第 %d 次)", esp_err_to_name(err), attempt + 1);
        }
        esp_http_client_cleanup(client);
    }

    free(json_str);
    return final_err;
}

/* ──────────────────────────────── 公共接口 ─── */

void todo_backend_http_trigger_fetch(void)
{
    if (s_refresh_sem) {
        xSemaphoreGive(s_refresh_sem);
    }
}

esp_err_t todo_backend_http_init(void)
{
    ESP_LOGI(TAG, "=== HTTP 后端启动 ===");
    ESP_LOGI(TAG, "  bridge URL     : %s", CONFIG_TODO_BRIDGE_URL);
    ESP_LOGI(TAG, "  device_id      : %s", CONFIG_TODO_DEVICE_ID);
    ESP_LOGI(TAG, "  刷新间隔       : %ds", CONFIG_TODO_HTTP_REFRESH_INTERVAL_S);

    /* ── 注册 cmd 回调 ── */
    todo_client_register_backend(http_send_cmd);

    /* ── 创建后台轮询任务（信号量控制间隔与手动触发）── */
    s_refresh_sem = xSemaphoreCreateBinary();
    configASSERT(s_refresh_sem != NULL);

    xTaskCreate(http_poll_task, "http_poll", 4096, NULL,
                tskIDLE_PRIORITY + 2, NULL);

    /* 立即触发首次拉取 */
    xSemaphoreGive(s_refresh_sem);

    ESP_LOGI(TAG, "HTTP 后端就绪，首次快照拉取已触发");
    return ESP_OK;
}

#else /* !CONFIG_TODO_MODE_HTTP — 空桩 */

void      todo_backend_http_trigger_fetch(void) {}
esp_err_t todo_backend_http_init(void)          { return ESP_ERR_NOT_SUPPORTED; }

#endif /* CONFIG_TODO_MODE_HTTP */
