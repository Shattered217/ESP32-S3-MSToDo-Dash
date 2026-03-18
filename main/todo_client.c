/**
 * @file todo_client.c
 * @brief TODO 后端抽象层 + 线程安全的快照更新队列
 *
 * 不含任何网络实现；实际的 HTTP / MQTT 操作由
 * todo_backend_http.c 或 todo_backend_mqtt.c 完成。
 */

#include "todo_client.h"
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"

static const char *TAG = "todo_client";

/* ──────────────────────────────────── 后端回调 ── */

static todo_set_completed_fn_t s_set_completed_fn = NULL;

void todo_client_register_backend(todo_set_completed_fn_t fn)
{
    s_set_completed_fn = fn;
    ESP_LOGI(TAG, "后端已注册");
}

esp_err_t todo_client_set_completed(const char *todo_id,
                                    const char *list_id,
                                    bool completed)
{
    if (todo_id == NULL || list_id == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_set_completed_fn == NULL) {
        ESP_LOGE(TAG, "未注册后端，无法发送 cmd");
        return ESP_ERR_INVALID_STATE;
    }
    return s_set_completed_fn(todo_id, list_id, completed);
}

/* ──────────────────────────── 线程安全快照队列 ── */

static SemaphoreHandle_t s_snapshot_mutex = NULL;
static todo_list_t       s_pending_list;
static volatile bool     s_has_pending    = false;

/**
 * 延迟初始化 mutex（在第一次 post/take 调用时创建）
 * 避免在 app_main 之前使用 FreeRTOS API 的问题。
 */
static void ensure_mutex(void)
{
    if (s_snapshot_mutex == NULL) {
        s_snapshot_mutex = xSemaphoreCreateMutex();
        configASSERT(s_snapshot_mutex != NULL);
    }
}

void todo_client_post_snapshot_update(const todo_list_t *list)
{
    if (list == NULL) {
        return;
    }
    ensure_mutex();

    if (xSemaphoreTake(s_snapshot_mutex, pdMS_TO_TICKS(200)) == pdTRUE) {
        memcpy(&s_pending_list, list, sizeof(todo_list_t));
        s_has_pending = true;
        xSemaphoreGive(s_snapshot_mutex);
        ESP_LOGI(TAG, "快照已入队（%d 条任务）", list->count);
    } else {
        ESP_LOGW(TAG, "快照入队超时，已丢弃");
    }
}

bool todo_client_take_snapshot_update(todo_list_t *out_list)
{
    if (out_list == NULL) {
        return false;
    }
    ensure_mutex();

    bool got = false;
    if (xSemaphoreTake(s_snapshot_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        if (s_has_pending) {
            memcpy(out_list, &s_pending_list, sizeof(todo_list_t));
            s_has_pending = false;
            got = true;
        }
        xSemaphoreGive(s_snapshot_mutex);
    }
    return got;
}
