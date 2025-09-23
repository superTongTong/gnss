
#include "common.h"
#include <string.h>
#include "lte.h"
#include "mqtt.h"
#include <stdio.h>

LOG_MODULE_REGISTER(lte_test_app, LOG_LEVEL_INF);

int main(void) {
    LOG_INF("Starting nRF9151 eSIM MQTT Test");

    lte_init();

    char online_message[128];
    snprintf(online_message, sizeof(online_message), "{\"status\":\"online\"}");
   // Keep the connection alive and publish periodically
    int counter = 0;
    while (1) {
        counter++;
        LOG_INF("eSIM connection active - heartbeat #%d", counter);
        lte_check_signal_quality();
        // Initialize MQTT client and connect to broker
        mqtt_init();
        
        mqtt_publish_str(online_message, strlen(online_message));
        
        k_sleep(K_SECONDS(150)); // Send message every 150 seconds
    }

    return 0;
}
