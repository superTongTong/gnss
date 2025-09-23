#include "lte.h"
#include <modem/nrf_modem_lib.h>
#include <modem/lte_lc.h>
#include <nrf_modem_at.h>
#include <modem/modem_info.h>
#include <zephyr/net/http/client.h>
#include <zephyr/net/socket.h>
#include <date_time.h>  
#include <stdio.h>

LOG_MODULE_REGISTER(LTE, LOG_LEVEL_INF);

static K_SEM_DEFINE(lte_connected, 0, 1);
static K_SEM_DEFINE(data_received, 0, 1);

#define SERVER_HOST "horse.spinnov.com"
// #define SERVER_PORT 1880
#define SERVER_PORT 80
#define SERVER_PATH "send-data"
static uint8_t m_recv_buf[1024];
static int     m_socket              = -1;
static bool    m_connected_to_server = false;
static bool    m_connected_to_lte    = false;
static int     m_http_status         = 0;

// Signal quality tracking
static int16_t current_rsrp = 0;
static int16_t current_rsrq = 0;

static void request_signal_quality(void)
{
  int err;

  // Request neighbor cell measurements (includes signal strength)
  struct lte_lc_ncellmeas_params params = {0};
  err = lte_lc_neighbor_cell_measurement(&params);
  if (err)
  {
    LOG_WRN("Failed to request neighbor cell measurements: %d", err);
  }
  else
  {
    LOG_DBG("Neighbor cell measurement requested");
  }
}

static void lte_handler(const struct lte_lc_evt *const evt) {
    switch (evt->type) {
        case LTE_LC_EVT_NW_REG_STATUS:
            // Log ALL registration status events, not just successful ones
            LOG_INF("Network registration event received: %d", evt->nw_reg_status);
            
            switch (evt->nw_reg_status) {
                case LTE_LC_NW_REG_NOT_REGISTERED:
                    LOG_WRN("Registration status: Not registered, not searching");
                    break;
                case LTE_LC_NW_REG_REGISTERED_HOME:
                    LOG_INF("Registration status: Registered (home network)");
                    k_sem_give(&lte_connected);
                    m_connected_to_lte = true;
                    break;
                case LTE_LC_NW_REG_SEARCHING:
                    LOG_INF("Registration status: Searching for network...");
                    break;
                case LTE_LC_NW_REG_REGISTRATION_DENIED:
                    LOG_ERR("Registration status: REGISTRATION DENIED by network");
                    break;
                case LTE_LC_NW_REG_UNKNOWN:
                    LOG_WRN("Registration status: Unknown");
                    break;
                case LTE_LC_NW_REG_REGISTERED_ROAMING:
                    LOG_INF("Registration status: Registered (roaming)");
                    k_sem_give(&lte_connected);
                    m_connected_to_lte = true;
                    break;
                case LTE_LC_NW_REG_UICC_FAIL:
                    LOG_ERR("Registration status: UICC FAILURE (SIM card issue)");
                    break;
                default:
                    LOG_WRN("Registration status: Unknown code %d", evt->nw_reg_status);
                    break;
            }
            break;
            
        case LTE_LC_EVT_PSM_UPDATE:
            LOG_INF("PSM (Power Saving Mode) update received");
            break;
            
        case LTE_LC_EVT_EDRX_UPDATE:
            LOG_INF("eDRX (Extended Discontinuous Reception) update received");
            break;
            
        case LTE_LC_EVT_RRC_UPDATE:
            LOG_INF("RRC mode: %s", evt->rrc_mode == LTE_LC_RRC_MODE_CONNECTED ? "Connected" : "Idle");
            break;
            
        case LTE_LC_EVT_CELL_UPDATE:
            LOG_INF("Cell info updated - ID: %d, TAC: %d", evt->cell.id, evt->cell.tac);
            break;
            
        case LTE_LC_EVT_LTE_MODE_UPDATE:
            LOG_INF("LTE mode update: %d", evt->lte_mode);
            break;
            
        case LTE_LC_EVT_TAU_PRE_WARNING:
            LOG_INF("TAU pre-warning received");
            break;
            
        case LTE_LC_EVT_NEIGHBOR_CELL_MEAS:
            LOG_INF("Neighbor cell measurement event received");

            if (evt->cells_info.current_cell.id != LTE_LC_CELL_EUTRAN_ID_INVALID)
            {
            // Current cell information is available
            current_rsrp = RSRP_IDX_TO_DBM(evt->cells_info.current_cell.rsrp);
            current_rsrq = RSRQ_IDX_TO_DB(evt->cells_info.current_cell.rsrq);

            LOG_INF("Current cell: ID=%d, RSRP=%d dBm, RSRQ=%d dB",
                    evt->cells_info.current_cell.id,
                    current_rsrp,
                    current_rsrq);
            }

            if (evt->cells_info.ncells_count > 0)
            {
            // Neighboring cells information is available
            LOG_INF("Found %d neighbor cells", evt->cells_info.ncells_count);

            // for (int i = 0; i < evt->cells_info.ncells_count; i++)
            // {
            //     LOG_INF("Neighbor cell %d: PCI=%d, RSRP=%d dBm, RSRQ=%d dB",
            //             i + 1,
            //             evt->cells_info.neighbor_cells[i].phys_cell_id,
            //             RSRP_IDX_TO_DBM(evt->cells_info.neighbor_cells[i].rsrp),
            //             RSRQ_IDX_TO_DB(evt->cells_info.neighbor_cells[i].rsrq));
            // }
            }
            break;
            
        default:
            LOG_INF("LTE event type: %d", evt->type);
            break;
    }
}

void lte_init(void) {
    int err;
    char response[256];
    LOG_INF("Initializing modem library");
    err = nrf_modem_lib_init();
    if (err) {
        LOG_ERR("Failed to initialize the modem library, error: %d", err);
        return;
    }
     // Wait for modem to be ready
    k_sleep(K_SECONDS(1));
    
    // Set modem to full functionality
    err = nrf_modem_at_cmd(response, sizeof(response), "AT+CFUN=1");
    if (err == 0) {
        LOG_INF("Modem full functionality set: %s", response);
    } else {
        LOG_ERR("Failed to set modem functionality: %d", err);
    }
    
    LOG_INF("Modem initialization complete");
}

static void lte_connect_to_cellular(void) {
    if (m_connected_to_lte) {
        LOG_INF("Already connected to LTE network");
        return;
    }
    LOG_INF("Connecting to LTE network");
    int err;
    err = lte_lc_connect_async(lte_handler);
    if (err) {
        LOG_ERR("Error in lte_lc_connect_async, error: %d", err);
        return;
    }
    
    LOG_INF("Waiting for LTE connection (timeout: 120 seconds)...");
    err = k_sem_take(&lte_connected, K_SECONDS(120));
    
    if (err == 0) {
        LOG_INF("Connected to LTE network successfully");
    } else {
        LOG_ERR("LTE connection timeout after 120 seconds");
    }
}

static void lte_disconnect_from_cellular(void) {
    LOG_INF("Disconnecting from LTE network");
    lte_lc_power_off();
    m_connected_to_lte = false;
}

static void response_cb(struct http_response *rsp, enum http_final_call final_data, void *user_data) {

    // TODO get a response from server. We need the server to actually send something
    // to do something with this. Also need to see if and when HTTP_MORE_DATA might occur.

    LOG_INF("Response status %s", rsp->http_status);
    m_http_status = rsp->http_status_code;

    if (final_data == HTTP_DATA_MORE) {
        LOG_INF("Partial data received (%zd bytes)", rsp->data_len);
    } else if (final_data == HTTP_DATA_FINAL) {
        LOG_INF("All the data received (%zd bytes)", rsp->data_len);
        k_sem_give(&data_received);
    }
}

static int lte_connect_to_server(void) {
    m_socket = -1;

    struct addrinfo hints, *res, *result;
    int             errcode;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family   = PF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags |= AI_CANONNAME;

    errcode = getaddrinfo(SERVER_HOST, NULL, &hints, &result);
    if (errcode != 0) {
        LOG_ERR("getaddrinfo");
        return errcode;
    }

    res = result;

    struct sockaddr_in6 in6 = {};
    struct sockaddr_in  in  = {};

    while (res && !m_connected_to_server) {
        switch (res->ai_family) {
            case AF_INET: {
                in          = *(struct sockaddr_in *)res->ai_addr;
                in.sin_port = htons(SERVER_PORT);

                char temp[INET_ADDRSTRLEN];
                LOG_INF("%s resolved to %s", SERVER_HOST, inet_ntop(AF_INET, &in.sin_addr, temp, INET_ADDRSTRLEN));

                m_socket = socket(AF_INET, SOCK_STREAM, 0);
                if (m_socket < 0) {
                    LOG_ERR("Error creating socket");
                    return m_socket;
                }
                if (connect(m_socket, (const struct sockaddr *)&in, sizeof(struct sockaddr_in)) < 0) {
                    LOG_INF("Failed to connect");
                    close(m_socket);
                    m_socket = -1;
                } else {
                    LOG_INF("Connected");
                    m_connected_to_server = true;
                }
            } break;
            case AF_INET6: {
                in6           = *(struct sockaddr_in6 *)res->ai_addr;
                in6.sin6_port = htons(SERVER_PORT);
                char temp[INET6_ADDRSTRLEN];
                LOG_INF("%s resolved to %s", SERVER_HOST, inet_ntop(AF_INET6, &in6.sin6_addr, temp, INET6_ADDRSTRLEN));

                m_socket = socket(AF_INET6, SOCK_STREAM, 0);
                if (m_socket < 0) {
                    LOG_ERR("Error creating socket");
                    return m_socket;
                }
                if (connect(m_socket, (const struct sockaddr *)&in6, sizeof(struct sockaddr_in6)) < 0) {
                    LOG_INF("Failed to connect");
                    close(m_socket);
                    m_socket = -1;
                } else {
                    LOG_INF("Connected");
                    m_connected_to_server = true;
                }
            } break;
        }

        res = res->ai_next;
    }

    freeaddrinfo(result);
    return m_socket;
}

int lte_send_data(const void *request, size_t size, bool disconnect) {
    int result = -1;
    lte_connect_to_cellular(); // TODO: add timeout
    lte_connect_to_server();   // TODO: add timeout

    if (m_socket >= 0) { // 0 is a valid socket on Zephyr?
        struct http_request req = {0};

        req.method       = HTTP_POST;
        req.url          = SERVER_PATH;
        req.host         = SERVER_HOST;
        req.protocol     = "HTTP/1.1";
        req.response     = response_cb;
        req.recv_buf     = m_recv_buf;
        req.recv_buf_len = sizeof(m_recv_buf);

        /* sock is a file descriptor referencing a socket that has been connected
         * to the HTTP server.
         */
        int ret = http_client_req(m_socket, &req, 5000, NULL);
        if (ret > 0) {
            LOG_INF("Request sent, waiting for response");
            k_sem_take(&data_received, K_FOREVER); // TODO: add timeout
            close(m_socket);
            m_socket              = -1;
            m_connected_to_server = false;
            result                = m_http_status;
            m_http_status         = 0;
        } else {
            LOG_INF("Could not send request");
            result = -2;
        }
    } else {
        LOG_INF("Error connecting to server");
        result = -3;
    }

    if (disconnect) {
        LOG_INF("Disconnecting from cellular");
        lte_disconnect_from_cellular();
    }
    return result;
}

void lte_check_signal_quality(void) {
    lte_connect_to_cellular(); 
    // Request measurement
    request_signal_quality();
    
};