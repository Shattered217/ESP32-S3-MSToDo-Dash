/**
 * @file todo_snapshot_parser.c
 * @brief 解析来自 bridge 的任务快照 JSON
 *
 * JSON 字段映射：
 *   task_id   → todo_item_t.id
 *   list_id   → todo_item_t.listId
 *   title     → todo_item_t.title
 *   status    → todo_item_t.is_completed
 *   note      → todo_item_t.body  （长按弹窗显示）
 *   reminder  → todo_item_t.last_modified_date（卡片时间标签）
 *   due       → todo_item_t.last_modified_date（reminder 缺失时备用）
 */

#include "todo_snapshot_parser.h"
#include <string.h>
#include "cJSON.h"
#include "esp_log.h"

static const char *TAG = "snapshot_parser";

esp_err_t todo_snapshot_parse(const char *json_str, todo_list_t *out_list)
{
    if (json_str == NULL || out_list == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    memset(out_list, 0, sizeof(todo_list_t));

    cJSON *root = cJSON_Parse(json_str);
    if (root == NULL) {
        ESP_LOGE(TAG, "JSON 解析失败，原始数据前64字节: %.64s", json_str);
        return ESP_FAIL;
    }

    cJSON *tasks_arr = cJSON_GetObjectItem(root, "tasks");
    if (!cJSON_IsArray(tasks_arr)) {
        ESP_LOGE(TAG, "快照缺少 tasks 数组");
        cJSON_Delete(root);
        return ESP_FAIL;
    }

    int total = cJSON_GetArraySize(tasks_arr);
    out_list->count = (total > MAX_TODOS) ? MAX_TODOS : total;

    ESP_LOGI(TAG, "快照包含 %d 条任务（显示 %d 条）", total, out_list->count);

    for (int i = 0; i < out_list->count; i++) {
        cJSON *item = cJSON_GetArrayItem(tasks_arr, i);
        if (!item) {
            continue;
        }

        todo_item_t *t = &out_list->items[i];

        /* task_id → id */
        cJSON *task_id = cJSON_GetObjectItem(item, "task_id");
        if (cJSON_IsString(task_id)) {
            strncpy(t->id, task_id->valuestring, TODO_ID_MAX_LEN - 1);
        }

        /* list_id → listId */
        cJSON *list_id = cJSON_GetObjectItem(item, "list_id");
        if (cJSON_IsString(list_id)) {
            strncpy(t->listId, list_id->valuestring, TODO_LIST_ID_MAX_LEN - 1);
        }

        /* title → title */
        cJSON *title = cJSON_GetObjectItem(item, "title");
        if (cJSON_IsString(title)) {
            strncpy(t->title, title->valuestring, TODO_TITLE_MAX_LEN - 1);
        }

        /* status: "completed" → is_completed=true，其余 false */
        cJSON *status = cJSON_GetObjectItem(item, "status");
        if (cJSON_IsString(status)) {
            t->is_completed = (strcmp(status->valuestring, "completed") == 0);
        }

        /* note → body（长按弹窗显示任务简介） */
        cJSON *note = cJSON_GetObjectItem(item, "note");
        if (cJSON_IsString(note) && note->valuestring[0] != '\0') {
            strncpy(t->body, note->valuestring, TODO_BODY_MAX_LEN - 1);
        }

        /* ── 时间字段处理 ──
         *
         * 优先级：reminder > due
         * 将选定的时间字符串存入 last_modified_date，UI 用它渲染卡片时间标签。
         *
         * UI 渲染规则（todo_ui.c）：
         *   len >= 16  "YYYY-MM-DD HH:MM"  → 显示 "MM-DD HH:MM"
         *   len >= 10  "YYYY-MM-DD"        → 显示 "MM-DD"
         *   其余                            → 不显示
         */
        const char *reminder_str = "";
        const char *due_str      = "";

        cJSON *reminder = cJSON_GetObjectItem(item, "reminder");
        if (cJSON_IsString(reminder) && reminder->valuestring[0] != '\0') {
            reminder_str = reminder->valuestring;
        }

        cJSON *due = cJSON_GetObjectItem(item, "due");
        if (cJSON_IsString(due) && due->valuestring[0] != '\0') {
            due_str = due->valuestring;
        }

        /* 优先用 reminder_local，没有则用 due_date */
        if (strlen(reminder_str) >= 10) {
            strncpy(t->last_modified_date, reminder_str, TODO_DATE_MAX_LEN - 1);
        } else if (strlen(due_str) >= 10) {
            strncpy(t->last_modified_date, due_str, TODO_DATE_MAX_LEN - 1);
        }

        ESP_LOGI(TAG, "  [%d] \"%s\" %s  时间=%s",
                 i, t->title,
                 t->is_completed ? "[已完成]" : "[未完成]",
                 t->last_modified_date[0] ? t->last_modified_date : "(无)");
    }

    cJSON_Delete(root);
    return ESP_OK;
}
