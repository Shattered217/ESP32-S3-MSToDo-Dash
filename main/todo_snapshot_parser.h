/**
 * @file todo_snapshot_parser.h
 * @brief 解析来自 bridge 的任务快照 JSON
 *
 * 快照格式：
 * {
 *   "device_id": "esp32-1",
 *   "timestamp": "2026-03-18T08:24:53+08:00",
 *   "tasks": [
 *     {
 *       "task_id":       "AQMkADAw...",
 *       "list_id":       "AQMkADAw...",
 *       "title":         "任务标题",
 *       "status":        "notStarted",
 *       "due":           "2026-03-10",
 *       "reminder":      "2026-03-10 18:00"
 *     }
 *   ]
 * }
 */

#ifndef TODO_SNAPSHOT_PARSER_H
#define TODO_SNAPSHOT_PARSER_H

#include "todo_client.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 将快照 JSON 字符串解析为 todo_list_t
 *
 * 字段映射：
 *   task_id        → todo_item_t.id
 *   list_id        → todo_item_t.listId
 *   title          → todo_item_t.title
 *   status=="completed" → todo_item_t.is_completed = true
 *   reminder       → todo_item_t.last_modified_date（用于列表卡片时间显示）
 *   due            → todo_item_t.last_modified_date（reminder 缺失时备用）
 *
 * @param json_str  输入的快照 JSON 字符串（必须以 '\0' 结尾）
 * @param out_list  输出的 todo_list_t
 * @return ESP_OK 成功，ESP_FAIL / ESP_ERR_INVALID_ARG 失败
 */
esp_err_t todo_snapshot_parse(const char *json_str, todo_list_t *out_list);

#ifdef __cplusplus
}
#endif

#endif /* TODO_SNAPSHOT_PARSER_H */
