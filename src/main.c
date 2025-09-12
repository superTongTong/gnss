#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <modem/lte_lc.h>
#include <nrf_modem_gnss.h>
#include <modem/nrf_modem_lib.h>
#include <nrf_modem_at.h>
#include <modem/at_cmd_custom.h>
// #include <modem/modem_info.h>

LOG_MODULE_REGISTER(gnss_app, LOG_LEVEL_INF);

static K_SEM_DEFINE(pvt_data_sem, 0, 1);

static struct nrf_modem_gnss_pvt_data_frame pvt_data;

static int send_at_cmd(const char *cmd)
{
	int err;
	char response[256];
	
	LOG_INF("Sending AT command: %s", cmd);
	
	err = nrf_modem_at_cmd(response, sizeof(response), "%s", cmd);
	if (err) {
		LOG_ERR("AT command failed, error: %d", err);
		return err;
	}
	
	LOG_INF("AT response: %s", response);
	return 0;
}

static void gnss_event_handler(int event)
{
	switch (event) {
		
		case NRF_MODEM_GNSS_EVT_PVT:
			// LOG_INF("NRF_MODEM_GNSS_EVT_PVT:");
			if (nrf_modem_gnss_read(&pvt_data, sizeof(pvt_data), NRF_MODEM_GNSS_DATA_PVT) != 0) {
				LOG_INF("Error reading PVT data");
			} else {
				k_sem_give(&pvt_data_sem);
			}
			break;

		case NRF_MODEM_GNSS_EVT_FIX:
			LOG_INF("--------------------");
			LOG_INF("      GNSS FIX      ");
			LOG_INF("--------------------");
			break;

		case NRF_MODEM_GNSS_EVT_NMEA:
			//LOG_INF("NRF_MODEM_GNSS_EVT_NMEA:");
			break;

		case NRF_MODEM_GNSS_EVT_AGNSS_REQ:
			LOG_INF("NRF_MODEM_GNSS_EVT_AGNSS_REQ:");
			break;

		default:
			LOG_INF("Unknown GNSS Event %d", event);
			break;
	}
}

int main(void)
{
	int err;
	// char buf[80];

	LOG_INF("nRF9151 GNSS Example (%s)", CONFIG_BOARD);

	if ((err = nrf_modem_lib_init())) {
		LOG_ERR("Failed initializing modem library, error: %d", err);
		return -1;
	}

	/* Add a small delay after modem init to ensure the modem is ready for AT commands */
	k_sleep(K_MSEC(100));

	(send_at_cmd("AT%XANTCFG=1"));
	/* Allow some time between AT commands */
	k_sleep(K_MSEC(100));

	send_at_cmd("AT%XFSSYNC");

	/* Allow some time between AT commands and next operations */
	k_sleep(K_MSEC(100));

	// if ((err = modem_info_init())) {
	// 	LOG_INF("MODEM: Failed initializing modem info module, error: %d", err);
	// }

	// if ((modem_info_string_get(MODEM_INFO_FW_VERSION, buf, 80) > 0)) {
	// 	LOG_INF("Modem FW Ver: %s", buf);
	// }

	if ((err = lte_lc_func_mode_set(LTE_LC_FUNC_MODE_ACTIVATE_GNSS))) {
		LOG_ERR("Failed enabling GNSS Functional Mode, error: %d", err);
	}

	if ((err = nrf_modem_gnss_event_handler_set(gnss_event_handler))) {
		LOG_ERR("Failed to set GNSS event handler, error: %d", err);
	}

	// Set to 0 for single fix mode. GNSS will switch off after valid
	// fix or when fix_retry_set has been reached.
	// Set to 1 for continuous navigation. GNSS receiver to produce
	// PVT @ 1Hz
	nrf_modem_gnss_fix_interval_set(1);
	// Number of times to try for a fix
	nrf_modem_gnss_fix_retry_set(0);


	// /* Enable all supported NMEA messages. */
	// uint16_t nmea_mask = 	NRF_MODEM_GNSS_NMEA_RMC_MASK |
	// 						NRF_MODEM_GNSS_NMEA_GGA_MASK |
	// 						NRF_MODEM_GNSS_NMEA_GLL_MASK |
	// 						NRF_MODEM_GNSS_NMEA_GSA_MASK |
	// 						NRF_MODEM_GNSS_NMEA_GSV_MASK;

	// if (nrf_modem_gnss_nmea_mask_set(nmea_mask) != 0) {
	// 	LOG_INF("Failed to set GNSS NMEA mask");
	// }


	// Enable low accuracy mode
	if ((err = nrf_modem_gnss_use_case_set(NRF_MODEM_GNSS_USE_CASE_LOW_ACCURACY))) {
		LOG_ERR("Failed to set low accuracy mode, error %d", err);
	}

	if ((err = nrf_modem_gnss_start() != 0)) {
		LOG_ERR("Failed to start GNSS, error %d", err);
	}

	while (1) {

		k_sleep(K_MSEC(1000));

		if (k_sem_take(&pvt_data_sem, K_NO_WAIT) != 0) {
		// LOG_INF("Input data not available!");
		} else {

			if (pvt_data.flags && NRF_MODEM_GNSS_PVT_FLAG_FIX_VALID) {
				LOG_INF("Latitude: %.06f Longitude: %.06f", pvt_data.latitude, pvt_data.longitude);
			} else {
				LOG_INF("No fix available, keep searching...");
				
				//int fix = 0;
				for (int i = 0; i < NRF_MODEM_GNSS_MAX_SATELLITES; ++i) {
					if (pvt_data.sv[i].sv > 0) {
						LOG_INF("sv: %d, cn0: %d, signal: %d", pvt_data.sv[i].sv, pvt_data.sv[i].cn0, pvt_data.sv[i].signal);
					}
				}
				
			}
		}
	}

	if ((err = nrf_modem_gnss_stop() != 0)) {
		LOG_ERR("Failed to stop GNSS, error %d", err);
	}
}