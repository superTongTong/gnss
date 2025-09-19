#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/mqtt.h>
#include <zephyr/net/socket.h>
#include <zephyr/random/random.h>
#include <modem/lte_lc.h>
#include <modem/pdn.h>
#include <modem/nrf_modem_lib.h>
#include <nrf_modem_at.h>
#include <string.h>

LOG_MODULE_REGISTER(lte_test_app, LOG_LEVEL_INF);

static K_SEM_DEFINE(lte_connected, 0, 1);
static K_SEM_DEFINE(mqtt_connected, 0, 1);

/* MQTT Configuration */
#define MQTT_BROKER_HOSTNAME "horse.spinnov.com"
#define MQTT_BROKER_PORT     1883
#define MQTT_CLIENT_ID       "nrf9151_esim_client"
#define MQTT_TOPIC           "esim/status"

/* MQTT Client instance */
static struct mqtt_client client_ctx;
static uint8_t rx_buffer[128];
static uint8_t tx_buffer[128];
static struct sockaddr_storage broker;

/* MQTT event handler */
static void mqtt_evt_handler(struct mqtt_client *const client,
			      const struct mqtt_evt *evt)
{
	switch (evt->type) {
	case MQTT_EVT_CONNACK:
		if (evt->result != 0) {
			LOG_ERR("MQTT connect failed %d", evt->result);
			break;
		}
		LOG_INF("MQTT client connected!");
		k_sem_give(&mqtt_connected);
		break;

	case MQTT_EVT_DISCONNECT:
		LOG_INF("MQTT client disconnected %d", evt->result);
		break;

	case MQTT_EVT_PUBACK:
		if (evt->result != 0) {
			LOG_ERR("MQTT PUBACK error %d", evt->result);
			break;
		}
		LOG_INF("MQTT message published successfully");
		break;

	default:
		break;
	}
}

static int mqtt_broker_init(void)
{
	struct sockaddr_in *broker4 = (struct sockaddr_in *)&broker;

	broker4->sin_family = AF_INET;
	broker4->sin_port = htons(MQTT_BROKER_PORT);
	
	/* Resolve hostname */
	struct zsock_addrinfo hints = {
		.ai_family = AF_INET,
		.ai_socktype = SOCK_STREAM,
	};
	struct zsock_addrinfo *result;
	
	int err = zsock_getaddrinfo(MQTT_BROKER_HOSTNAME, NULL, &hints, &result);
	if (err) {
		LOG_ERR("Failed to resolve hostname %s, error: %d", MQTT_BROKER_HOSTNAME, err);
		return err;
	}
	
	memcpy(&broker4->sin_addr, &((struct sockaddr_in *)result->ai_addr)->sin_addr, 
	       sizeof(struct in_addr));
	
	zsock_freeaddrinfo(result);
	
	LOG_INF("MQTT broker %s resolved", MQTT_BROKER_HOSTNAME);
	return 0;
}

static int setup_mqtt_client(void)
{
	int err;

	mqtt_client_init(&client_ctx);

	/* Setup MQTT client */
	client_ctx.broker = &broker;
	client_ctx.evt_cb = mqtt_evt_handler;
	client_ctx.client_id.utf8 = (uint8_t *)MQTT_CLIENT_ID;
	client_ctx.client_id.size = strlen(MQTT_CLIENT_ID);
	client_ctx.password = NULL;
	client_ctx.user_name = NULL;
	client_ctx.protocol_version = MQTT_VERSION_3_1_1;

	/* Setup MQTT buffers */
	client_ctx.rx_buf = rx_buffer;
	client_ctx.rx_buf_size = sizeof(rx_buffer);
	client_ctx.tx_buf = tx_buffer;
	client_ctx.tx_buf_size = sizeof(tx_buffer);

	/* Setup broker connection */
	err = mqtt_broker_init();
	if (err) {
		return err;
	}

	LOG_INF("MQTT client initialized");
	return 0;
}

static int connect_mqtt_broker(void)
{
	int err;

	err = mqtt_connect(&client_ctx);
	if (err) {
		LOG_ERR("Failed to connect to MQTT broker, error: %d", err);
		return err;
	}

	LOG_INF("Connecting to MQTT broker %s:%d", MQTT_BROKER_HOSTNAME, MQTT_BROKER_PORT);
	
	/* Wait for connection */
	err = k_sem_take(&mqtt_connected, K_SECONDS(30));
	if (err) {
		LOG_ERR("MQTT connection timeout");
		return err;
	}

	return 0;
}

static int mqtt_publish_online_status(void)
{
	struct mqtt_publish_param param;
	char message[] = "eSIM online - nRF9151 connected to Vodafone";

	param.message.topic.qos = MQTT_QOS_1_AT_LEAST_ONCE;
	param.message.topic.topic.utf8 = (uint8_t *)MQTT_TOPIC;
	param.message.topic.topic.size = strlen(MQTT_TOPIC);
	param.message.payload.data = message;
	param.message.payload.len = strlen(message);
	param.message_id = sys_rand32_get();
	param.dup_flag = 0U;
	param.retain_flag = 0U;

	LOG_INF("Publishing to topic: %s", MQTT_TOPIC);
	LOG_INF("Message: %s", message);

	return mqtt_publish(&client_ctx, &param);
}

/* LTE event handler */
static void lte_handler(const struct lte_lc_evt *const evt)
{
    switch (evt->type) {
    case LTE_LC_EVT_NW_REG_STATUS:
        if ((evt->nw_reg_status == LTE_LC_NW_REG_REGISTERED_HOME) ||
            (evt->nw_reg_status == LTE_LC_NW_REG_REGISTERED_ROAMING)) {
            LOG_INF("Network registration successful");
            k_sem_give(&lte_connected);
        }else {
            LOG_WRN("Network registration failed or in progress, status: %d", evt->nw_reg_status);
        }
        break;
    case LTE_LC_EVT_RRC_UPDATE:
        LOG_INF("RRC mode: %s",
            evt->rrc_mode == LTE_LC_RRC_MODE_CONNECTED ?
            "Connected" : "Idle");
        break;
    case LTE_LC_EVT_CELL_UPDATE:
        LOG_INF("Cell info updated - ID: %d, TAC: %d", evt->cell.id, evt->cell.tac);
        break;
	case LTE_LC_EVT_PSM_UPDATE:
        LOG_INF("PSM update received");
        break;
    case LTE_LC_EVT_EDRX_UPDATE:
        LOG_INF("eDRX update received");
        break;
    default:
        LOG_INF("LTE event: %d", evt->type);
        break;
    }
}

/* PDN event handler */
static void pdn_event_handler(uint8_t cid, enum pdn_event event, int reason)
{
    switch (event) {
    case PDN_EVENT_ACTIVATED:
        LOG_INF("PDN context %d activated", cid);
        break;
    case PDN_EVENT_DEACTIVATED:
        LOG_INF("PDN context %d deactivated", cid);
        break;
    case PDN_EVENT_CNEC_ESM:
        LOG_ERR("PDN context %d error, ESM %d", cid, reason);
        break;
    default:
        break;
    }
}

static int establish_lte_connection(void)
{
    int err;
    uint8_t pdn_id = 0;
    char apn[] = "brel.iot";
    
    LOG_INF("Establishing LTE-M connection with Vodafone APN: %s", apn);
    
    /* Configure PDN with Vodafone APN */
    err = pdn_ctx_configure(pdn_id, apn, PDN_FAM_IPV4, NULL);
    if (err) {
        LOG_ERR("Failed to configure PDN context, error: %d", err);
        return err;
    }
    
    /* Register event handlers */
    err = pdn_default_ctx_cb_reg(pdn_event_handler);
    if (err) {
        LOG_ERR("Failed to register PDN event handler, error: %d", err);
        return err;
    }
    
    lte_lc_register_handler(lte_handler);
    
    /* Set LTE mode to LTE-M only */
    err = lte_lc_system_mode_set(LTE_LC_SYSTEM_MODE_LTEM, LTE_LC_SYSTEM_MODE_PREFER_AUTO);
    if (err) {
        LOG_ERR("Failed to set LTE-M mode, error: %d", err);
        return err;
    }
    
    /* Connect to LTE network */
    err = lte_lc_connect_async(lte_handler);
    if (err) {
        LOG_ERR("Failed to start LTE connection, error: %d", err);
        return err;
    }
    
    /* Wait for LTE connection with periodic status checks */
    LOG_INF("Waiting for LTE connection...");
    
    for (int i = 0; i < 12; i++) {  // 12 x 10 seconds = 120 seconds total
        err = k_sem_take(&lte_connected, K_SECONDS(10));
        if (err == 0) {
            break;  // Connection successful
        }
        
        LOG_INF("Still waiting for LTE connection... (%d/12)", i + 1);
        
        /* Check current status */
        enum lte_lc_nw_reg_status status;
        if (lte_lc_nw_reg_status_get(&status) == 0) {
            LOG_INF("Current registration status: %d", status);
        }
        
        /* After 60 seconds, try to force a reconnection */
        if (i == 6) {
            LOG_INF("Forcing LTE reconnection attempt...");
            lte_lc_offline();
            k_sleep(K_SECONDS(2));
            lte_lc_connect_async(lte_handler);
        }
    }
    
    if (err) {
        LOG_ERR("LTE connection timeout after 120 seconds");
        return err;
    }
    
    LOG_INF("LTE connection established");
    
    /* Activate PDN context */
    err = pdn_activate(pdn_id, NULL, NULL);
    if (err) {
        LOG_ERR("Failed to activate PDN context, error: %d", err);
        return err;
    }
    
    LOG_INF("LTE-M connection complete - device is online");
    
    /* Small delay to ensure network is fully ready */
    k_sleep(K_SECONDS(2));
    
    /* Initialize MQTT client */
    LOG_INF("Setting up MQTT client...");
    err = setup_mqtt_client();
    if (err) {
        LOG_ERR("Failed to setup MQTT client, error: %d", err);
        return err;
    }
    
    /* Connect to MQTT broker */
    LOG_INF("Connecting to MQTT broker...");
    err = connect_mqtt_broker();
    if (err) {
        LOG_ERR("Failed to connect to MQTT broker, error: %d", err);
        return err;
    }
    
    /* Publish online status */
    LOG_INF("Publishing eSIM online status...");
    err = mqtt_publish_online_status();
    if (err) {
        LOG_ERR("Failed to publish MQTT message, error: %d", err);
        return err;
    }
    
    LOG_INF("eSIM online message sent to horse.spinnov.com successfully!");
    return 0;
}

int main(void)
{
    int err;

    LOG_INF("nRF9151 LTE-M Connectivity Test");

    /* Initialize modem library */
    err = nrf_modem_lib_init();
    if (err) {
        LOG_ERR("Failed to initialize modem library, error: %d", err);
        return -1;
    }

    k_sleep(K_MSEC(1000));

    /* Establish LTE-M connection */
    err = establish_lte_connection();
    if (err) {
        LOG_ERR("Failed to establish LTE connection");
        return -1;
    }

    /* Keep connection active and monitor status */
    while (1) {
        LOG_INF("LTE and MQTT connections active");
        
        /* Keep MQTT connection alive */
        err = mqtt_live(&client_ctx);
        if (err) {
            LOG_WRN("MQTT keepalive failed, error: %d", err);
        }
        
        k_sleep(K_SECONDS(60));
    }
}