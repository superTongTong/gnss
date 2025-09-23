#include "mqtt.h"
#include <zephyr/net/mqtt.h>
#include <zephyr/net/socket.h>
#include <nrf_modem_at.h>

LOG_MODULE_REGISTER(MQTT, LOG_LEVEL_INF);

/* Buffers for MQTT client. */
static uint8_t rx_buffer[256];
static uint8_t tx_buffer[256];

/* MQTT client context */
static struct mqtt_client client_ctx;

static struct pollfd fds[1];

/* MQTT Broker address information. */
static struct sockaddr_storage broker;
static bool                    connected = false;

static void mqtt_evt_handler(struct mqtt_client *const client, const struct mqtt_evt *evt) {
    int err;

    switch (evt->type) {
        case MQTT_EVT_CONNACK:
            if (evt->result != 0) {
                LOG_ERR("MQTT connect failed %d", evt->result);
                break;
            }

            connected = true;
            LOG_INF("MQTT client connected!");
            break;

        case MQTT_EVT_DISCONNECT:
            LOG_INF("MQTT client disconnected %d", evt->result);
            connected = false;
            break;

        case MQTT_EVT_PUBACK:
            if (evt->result != 0) {
                LOG_ERR("MQTT PUBACK error %d", evt->result);
                break;
            }

            LOG_INF("PUBACK packet id: %u", evt->param.puback.message_id);
            break;

        case MQTT_EVT_PUBREC:
            if (evt->result != 0) {
                LOG_ERR("MQTT PUBREC error %d", evt->result);
                break;
            }

            LOG_INF("PUBREC packet id: %u", evt->param.pubrec.message_id);

            const struct mqtt_pubrel_param rel_param = {
                .message_id = evt->param.pubrec.message_id};

            err = mqtt_publish_qos2_release(client, &rel_param);
            if (err != 0) {
                LOG_ERR("Failed to send MQTT PUBREL: %d", err);
            }
            break;

        case MQTT_EVT_PUBCOMP:
            if (evt->result != 0) {
                LOG_ERR("MQTT PUBCOMP error %d", evt->result);
                break;
            }

            LOG_INF("PUBCOMP packet id: %u", evt->param.pubcomp.message_id);
            break;

        case MQTT_EVT_PINGRESP:
            LOG_INF("PINGRESP packet");
            break;

        default:
            break;
    }
}

static int broker_init(void) {
        int              err;
    struct addrinfo *result;
    struct addrinfo *addr;
    struct addrinfo  hints = {
         .ai_family   = AF_INET,
         .ai_socktype = SOCK_STREAM};

    LOG_INF("Resolving hostname: %s", MQTT_BROKER_HOSTNAME);

    // Try DNS resolution with retries
    for (int retry = 0; retry < 5; retry++) {
        LOG_INF("DNS resolution attempt %d/5", retry + 1);
        
        err = getaddrinfo(MQTT_BROKER_HOSTNAME, NULL, &hints, &result);
        if (err == 0) {
            LOG_INF("DNS resolution successful");
            break;
        }
        
        LOG_WRN("getaddrinfo failed: %d", err);
        
        // Print specific error meaning
        switch (err) {
            case -EAGAIN:
                LOG_WRN("DNS temporary failure (EAGAIN) - retrying...");
                break;
            case -ENOENT:
                LOG_WRN("Hostname not found - check if %s is correct", MQTT_BROKER_HOSTNAME);
                break;
            case -ENOMEM:
                LOG_ERR("Memory allocation failure");
                return err;
            default:
                LOG_WRN("DNS error: %d - retrying...", err);
                break;
        }
        
        if (retry < 4) {
            k_sleep(K_SECONDS(3)); // Wait before retry
        }
    }
    
    if (err != 0) {
        LOG_ERR("DNS resolution failed after 5 attempts: %d", err);
        return err;
    }

    addr = result;

    /* Look for address of the broker. */
    while (addr != NULL) {
        /* IPv4 Address. */
        if (addr->ai_addrlen == sizeof(struct sockaddr_in)) {
            struct sockaddr_in *broker4 =
                ((struct sockaddr_in *)&broker);
            char ipv4_addr[NET_IPV4_ADDR_LEN];

            broker4->sin_addr.s_addr =
                ((struct sockaddr_in *)addr->ai_addr)
                    ->sin_addr.s_addr;
            broker4->sin_family = AF_INET;
            broker4->sin_port   = htons(MQTT_BROKER_PORT);

            inet_ntop(AF_INET, &broker4->sin_addr.s_addr, ipv4_addr, sizeof(ipv4_addr));
            LOG_INF("IPv4 Address found %s", (char *)(ipv4_addr));

            break;
        } else {
            LOG_ERR("ai_addrlen = %u should be %u or %u", (unsigned int)addr->ai_addrlen, (unsigned int)sizeof(struct sockaddr_in), (unsigned int)sizeof(struct sockaddr_in6));
        }

        addr = addr->ai_next;
    }

    /* Free the address. */
    freeaddrinfo(result);

    return err;
}

void mqtt_init(void) {
    int err;
    
    LOG_INF("Initializing MQTT client...");

    /* Resolves the configured hostname and initializes the MQTT broker structure */
    err = broker_init();
    if (err) {
        LOG_ERR("Failed to initialize broker connection: %d", err);
        return;
    }

    /* Wait a bit to ensure network is ready */
    k_sleep(K_SECONDS(2));
    
    /* Initializes the client instance. */
    mqtt_client_init(&client_ctx);

    /* MQTT client configuration */
    client_ctx.broker           = &broker;
    client_ctx.evt_cb           = mqtt_evt_handler;
    client_ctx.client_id.utf8   = (uint8_t *)"zephyr_mqtt_client";
    client_ctx.client_id.size   = sizeof("zephyr_mqtt_client") - 1;
    client_ctx.password         = NULL;
    client_ctx.user_name        = NULL;
    client_ctx.protocol_version = MQTT_VERSION_3_1_1;
    client_ctx.transport.type   = MQTT_TRANSPORT_NON_SECURE;

    /* MQTT buffers configuration */
    client_ctx.rx_buf      = rx_buffer;
    client_ctx.rx_buf_size = sizeof(rx_buffer);
    client_ctx.tx_buf      = tx_buffer;
    client_ctx.tx_buf_size = sizeof(tx_buffer);

    err = mqtt_connect(&client_ctx);
    if (err != 0) {
        LOG_ERR("Failed MQTT connection");
        return;
    }

    /* Wait for connection to complete */
    fds[0].fd     = client_ctx.transport.tcp.sock;
    fds[0].events = ZSOCK_POLLIN;
    poll(fds, 1, 5000);

    mqtt_input(&client_ctx);
}

void mqtt_publish_str(void *str, uint32_t len) {
    if (!connected) {
        LOG_INF("Not connected, skipping publish");
        return;
    }

    static uint16_t message_id = 0;

    struct mqtt_publish_param param = {
        .message.topic.qos        = 0,
        .message.topic.topic.utf8 = MQTT_PUB_TOPIC,
        .message.topic.topic.size = strlen(MQTT_PUB_TOPIC),
        .message.payload.data     = (uint8_t *)str,
        .message.payload.len      = len,
        .message_id               = message_id++,
        .dup_flag                 = 0,
        .retain_flag              = 0,
    };
    int err = mqtt_publish(&client_ctx, &param);
    if (err) {
        LOG_ERR("Failed to publish, code: %d", err);
        return;
    } else {
        LOG_INF("Publish success");
    }
}