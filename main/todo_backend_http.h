/**
 * @file todo_backend_http.h
 * @brief HTTP 模式后端（ESP32 主动拉取）
 *
 * 主流程（拉取）：
 *   ESP32 定期 GET  <BRIDGE_URL>/api/snapshot?device_id=<id>&limit=6
 *   ESP32        POST <BRIDGE_URL>/api/cmd  发送完成/未完成命令
 */

#ifndef TODO_BACKEND_HTTP_H
#define TODO_BACKEND_HTTP_H

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 启动 HTTP 后端
 *   - 注册 cmd 回调（todo_client_register_backend）
 *   - 启动后台轮询任务，立即执行首次快照拉取
 * @return ESP_OK 成功
 */
esp_err_t todo_backend_http_init(void);

/**
 * @brief 立即触发一次快照拉取（不阻塞调用方）
 *        通常在用户手动刷新时调用。
 */
void todo_backend_http_trigger_fetch(void);

#ifdef __cplusplus
}
#endif

#endif /* TODO_BACKEND_HTTP_H */
