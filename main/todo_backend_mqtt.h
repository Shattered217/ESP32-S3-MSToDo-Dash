/**
 * @file todo_backend_mqtt.h
 * @brief MQTT 模式后端
 *
 * - 连接 CONFIG_TODO_MQTT_BROKER_URI（支持 username/password、TLS）
 * - 订阅 mstodo/<device_id>/tasks（retained）→ 解析快照并刷新 UI
 * - 订阅 mstodo/<device_id>/ack（可选，用于接收 bridge 回执）
 * - 点按任务时发布 mstodo/<device_id>/cmd（cmd JSON，QoS 1）
 * - 断线后由 ESP-IDF MQTT 客户端自动重连
 */

#ifndef TODO_BACKEND_MQTT_H
#define TODO_BACKEND_MQTT_H

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 启动 MQTT 后端（连接 broker + 订阅 + 注册 set_completed 回调）
 * @return ESP_OK 成功
 */
esp_err_t todo_backend_mqtt_init(void);

/**
 * @brief 停止 MQTT 后端
 */
void todo_backend_mqtt_deinit(void);

#ifdef __cplusplus
}
#endif

#endif /* TODO_BACKEND_MQTT_H */
