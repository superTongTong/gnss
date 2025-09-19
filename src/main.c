
#include "common.h"
#include <string.h>
#include "lte.h"
#include "mqtt.h"

LOG_MODULE_REGISTER(lte_test_app, LOG_LEVEL_INF);

const char *massage = "{\"device\":\"nrf9151\",\"status\":\"esim_online\",\"provider\":\"vodafone\"}";

int main(void) {
    LOG_INF("Starting nRF9151 eSIM MQTT Test");

    lte_init();

    lte_obtain_time();
    // Initialize MQTT client and connect to broker
    LOG_INF("Initializing MQTT connection to horse.spinnov.com");
    mqtt_init();
    
    // Give MQTT some time to establish connection
    k_sleep(K_SECONDS(3));
    
    // Publish simple eSIM online message
    char *online_message = "esim is online";
    LOG_INF("Publishing message: %s", online_message);
    mqtt_publish_str(online_message, strlen(online_message));

   // Keep the connection alive and publish periodically
    int counter = 0;
    while (1) {
        counter++;
        LOG_INF("eSIM connection active - heartbeat #%d", counter);
        
        // Alternate between simple message and JSON
        if (counter % 2 == 1) {
            mqtt_publish_str(online_message, strlen(online_message));
        } else {
            mqtt_publish_str((void*)massage, strlen(massage));
        }
        
        k_sleep(K_SECONDS(60)); // Send message every 60 seconds
    }

    return 0;
}
