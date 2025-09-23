#include "lte.h"
#include <modem/nrf_modem_lib.h>
#include <modem/lte_lc.h>
#include <nrf_modem_at.h>
#include <stdio.h>
#include <modem/modem_info.h>
#include <zephyr/net/http/client.h>
#include <zephyr/net/socket.h>

LOG_MODULE_REGISTER(LTE, LOG_LEVEL_INF);

static K_SEM_DEFINE(lte_connected, 0, 1);
static bool m_connected_to_lte = false;

// Signal quality tracking
static int16_t current_rsrp = 0;
static int16_t current_rsrq = 0;

static void update_signal_quality_now(void) {
    int err;
    char response[256];
    
    err = nrf_modem_at_cmd(response, sizeof(response), "AT+CESQ");
    if (err == 0) {
        int rxlev, ber, rscp, ecn0, rsrq, rsrp;
        int parsed = sscanf(response, "+CESQ: %d,%d,%d,%d,%d,%d", 
                           &rxlev, &ber, &rscp, &ecn0, &rsrq, &rsrp);
        
        if (parsed == 6 && rsrq != 255 && rsrp != 255) {
            current_rsrp = (int16_t)(-140 + rsrp);           
            current_rsrq = (int16_t)(-19.5 + (rsrq * 0.5));  
            LOG_INF("Signal updated: RSRP=%d dBm, RSRQ=%d dB", current_rsrp, current_rsrq);
        }
    }
}

static void lte_handler(const struct lte_lc_evt *const evt) {
    switch (evt->type) {
        case LTE_LC_EVT_NW_REG_STATUS:
            if (evt->nw_reg_status == LTE_LC_NW_REG_REGISTERED_HOME || 
                evt->nw_reg_status == LTE_LC_NW_REG_REGISTERED_ROAMING) {
                LOG_INF("Connected to network");
                k_sem_give(&lte_connected);
                m_connected_to_lte = true;
            }
            break;
            
        case LTE_LC_EVT_NEIGHBOR_CELL_MEAS:
            if (evt->cells_info.current_cell.id != LTE_LC_CELL_EUTRAN_ID_INVALID) {
                current_rsrp = RSRP_IDX_TO_DBM(evt->cells_info.current_cell.rsrp);
                current_rsrq = RSRQ_IDX_TO_DB(evt->cells_info.current_cell.rsrq);
                LOG_INF("Signal from event: RSRP=%d dBm, RSRQ=%d dB", current_rsrp, current_rsrq);
            }
            break;
            
        default:
            break;
    }
}

void lte_init(void) {
    int err;
    char response[256];
    
    LOG_INF("Initializing modem");
    err = nrf_modem_lib_init();
    if (err) {
        LOG_ERR("Modem init failed: %d", err);
        return;
    }
    
    k_sleep(K_SECONDS(1));
    
    err = nrf_modem_at_cmd(response, sizeof(response), "AT+CFUN=1");
    if (err == 0) {
        LOG_INF("Modem ready");
    }
}

static void lte_connect_to_cellular(void) {
    if (m_connected_to_lte) {
        return;
    }
    
    LOG_INF("Connecting to LTE");
    int err = lte_lc_connect_async(lte_handler);
    if (err) {
        LOG_ERR("LTE connect failed: %d", err);
        return;
    }
    
    err = k_sem_take(&lte_connected, K_SECONDS(120));
    if (err == 0) {
        LOG_INF("LTE connected");
    } else {
        LOG_ERR("LTE timeout");
    }
}

void lte_check_signal_quality(void) {
    lte_connect_to_cellular();
    
    update_signal_quality_now();
    
    char online_message[128];
    snprintf(online_message, sizeof(online_message), 
             "{\"rsrp\":%d,\"rsrq\":%d}", current_rsrp, current_rsrq);
    
    mqtt_init();
    mqtt_publish_str(online_message, strlen(online_message));
}