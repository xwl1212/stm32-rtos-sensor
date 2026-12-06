#ifndef __MQTT_H
#define __MQTT_H

#include "main.h"

/*
 * MQTT 3.1.1 报文手工封装（只做 QoS0，够用且不涉及重发逻辑）。
 *
 * 报文结构：
 *   固定头  1 字节类型+标志，后面跟"剩余长度"（变长编码，1~4 字节）
 *   可变头  随报文类型不同
 *   payload 随报文类型不同
 *
 * 这里只负责"把字节拼好"，不负责发送。发送交给 Esp_TcpSend。
 */

/* 拼 CONNECT 报文，返回总字节数。client_id 必须在 broker 上唯一 */
uint16_t Mqtt_BuildConnect(uint8_t *buf, const char *client_id);

/* 拼 PUBLISH 报文（QoS0，无 packet id），返回总字节数 */
uint16_t Mqtt_BuildPublish(uint8_t *buf, const char *topic,
                           const uint8_t *payload, uint16_t plen);

#endif /* __MQTT_H */
