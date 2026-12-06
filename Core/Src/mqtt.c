#include "mqtt.h"
#include <string.h>

/* 写一个"MQTT 字符串"：先 2 字节大端长度，再内容 */
static uint16_t PutString(uint8_t *p, const char *s)
{
  uint16_t n = (uint16_t)strlen(s);

  p[0] = (uint8_t)(n >> 8);
  p[1] = (uint8_t)(n & 0xFF);
  memcpy(&p[2], s, n);

  return (uint16_t)(2 + n);
}

/*
 * 剩余长度变长编码：每字节低 7 位存数据，最高位表示"后面还有"。
 * 127 以内 1 字节；128 要写成 0x80,0x01；最大 4 字节。
 */
static uint8_t PutRemainLen(uint8_t *p, uint16_t len)
{
  uint8_t n = 0;
  uint8_t b;

  do
  {
    b = (uint8_t)(len % 128);
    len = (uint16_t)(len / 128);
    if (len > 0)
    {
      b = (uint8_t)(b | 0x80);
    }
    p[n++] = b;
  } while (len > 0);

  return n;
}

uint16_t Mqtt_BuildConnect(uint8_t *buf, const char *client_id)
{
  uint16_t n = 0;
  uint16_t body;

  /* 固定头：0x10 = CONNECT，低 4 位是标志位，CONNECT 必须全 0 */
  buf[n++] = 0x10;

  /* 剩余长度 = 可变头 + payload，先算出来再写 */
  body  = 10;                                        /* 可变头固定 10 字节 */
  body  = (uint16_t)(body + 2 + strlen(client_id));  /* client id 的 2 字节长度 + 内容 */
  n = (uint16_t)(n + PutRemainLen(&buf[n], body));

  /* 可变头 */
  n = (uint16_t)(n + PutString(&buf[n], "MQTT"));    /* 协议名，3.1.1 固定写 "MQTT" */
  buf[n++] = 0x04;                                   /* 协议级别 4 = MQTT 3.1.1 */
  buf[n++] = 0x02;                                   /* 连接标志：clean session = 1，其余全 0 */
  buf[n++] = 0x00;                                   /* keepalive 高字节 */
  buf[n++] = 0x3C;                                   /* keepalive 低字节，60 秒 */

  /* payload：只有 client id */
  n = (uint16_t)(n + PutString(&buf[n], client_id));

  return n;
}

uint16_t Mqtt_BuildPublish(uint8_t *buf, const char *topic,
                           const uint8_t *payload, uint16_t plen)
{
  uint16_t n = 0;
  uint16_t body;

  /* 固定头：0x30 = PUBLISH，QoS0（低 4 位全 0，没有 packet id） */
  buf[n++] = 0x30;

  /* 剩余长度 = topic 长度字段(2) + topic + payload */
  body = (uint16_t)(2 + strlen(topic) + plen);
  n = (uint16_t)(n + PutRemainLen(&buf[n], body));

  /* 可变头：topic */
  n = (uint16_t)(n + PutString(&buf[n], topic));

  /* payload：原样塞进去，broker 不解析内容 */
  memcpy(&buf[n], payload, plen);
  n = (uint16_t)(n + plen);

  return n;
}
