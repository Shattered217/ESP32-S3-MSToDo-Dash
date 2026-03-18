/**
 * @file todo_client.h
 * @brief TODO 数据结构定义 + 后端抽象接口
 *
 * todo_ui.c 调用 todo_client_set_completed() 触发完成/未完成命令，
 * 实际实现由运行时注册的后端（HTTP 或 MQTT）提供。
 *
 * 快照更新流程：
 *   后端（HTTP server / MQTT）收到快照 → todo_client_post_snapshot_update()
 *   主循环 → todo_client_take_snapshot_update() → todo_ui_update()
 */

#ifndef TODO_CLIENT_H
#define TODO_CLIENT_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ──────────────────────────────────────────────────────── 常量 ── */

#define MAX_TODOS            6
#define TODO_TITLE_MAX_LEN   64
#define TODO_BODY_MAX_LEN    128
#define TODO_ID_MAX_LEN      256
#define TODO_LIST_ID_MAX_LEN 256
#define TODO_DATE_MAX_LEN    32

/* ──────────────────────────────────────────────────────── 结构 ── */

/** @brief 单条 TODO 任务 */
typedef struct {
    char id[TODO_ID_MAX_LEN];
    char listId[TODO_LIST_ID_MAX_LEN];
    char title[TODO_TITLE_MAX_LEN];
    char body[TODO_BODY_MAX_LEN];
    bool is_completed;
    char importance[16];
    char last_modified_date[TODO_DATE_MAX_LEN];
} todo_item_t;

/** @brief TODO 列表（最多 MAX_TODOS 条） */
typedef struct {
    todo_item_t items[MAX_TODOS];
    int count;
    char default_listId[TODO_LIST_ID_MAX_LEN];
} todo_list_t;

/* ──────────────────────────────── 后端回调类型 ── */

/**
 * @brief 后端实现的"设置完成/未完成"回调原型
 * @param todo_id   任务 ID
 * @param list_id   列表 ID
 * @param completed true=完成，false=未完成
 * @return ESP_OK 成功
 */
typedef esp_err_t (*todo_set_completed_fn_t)(const char *todo_id,
                                             const char *list_id,
                                             bool completed);

/* ──────────────────────────────── 公共 API ── */

/**
 * @brief 注册后端实现的 set_completed 回调
 *        由 todo_backend_http_init() 或 todo_backend_mqtt_init() 调用。
 */
void todo_client_register_backend(todo_set_completed_fn_t fn);

/**
 * @brief 设置任务完成状态（UI 点按时调用，实际由注册的后端执行）
 * @return ESP_OK 成功；ESP_ERR_INVALID_STATE 未注册后端
 */
esp_err_t todo_client_set_completed(const char *todo_id,
                                    const char *list_id,
                                    bool completed);

/**
 * @brief 后端收到快照后调用此函数，将新列表放入待处理队列
 *        线程安全，可在任意 FreeRTOS 任务中调用。
 */
void todo_client_post_snapshot_update(const todo_list_t *list);

/**
 * @brief 主循环调用：若有待处理的快照更新则取出并返回 true
 *        线程安全，取出后内部标志自动清除。
 * @param out_list 输出：待渲染的快照列表
 * @return true 有更新，false 无更新
 */
bool todo_client_take_snapshot_update(todo_list_t *out_list);

#ifdef __cplusplus
}
#endif

#endif /* TODO_CLIENT_H */
