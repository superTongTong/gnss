#pragma once

#include "common.h"
#include <zephyr/kernel.h>
#include <zephyr/net/mqtt.h>
#include <zephyr/logging/log.h>

#define MQTT_PUB_TOPIC "esim/status"
#define MQTT_BROKER_HOSTNAME "horse.spinnov.com"
#define MQTT_BROKER_PORT     1883

void mqtt_init(void);
void mqtt_publish_str(void *str, uint32_t len);