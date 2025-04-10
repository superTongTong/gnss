#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <nrf_modem_at.h>
#include <nrf_modem_gnss.h>
#include <modem/lte_lc.h>
#include <modem/nrf_modem_lib.h>

// #include <date_time.h>

// How to make those macros used in the example code work?
// Just redefine them for now to amke the code build.
// #ifdef LOG_ERR
// #undef LOG_ERR
// #define LOG_ERR puts
// #endif

// #ifdef LOG_WRN
// #undef LOG_WRN
// #define LOG_WRN puts
// #endif

K_MSGQ_DEFINE(nmea_queue, sizeof(struct nrf_modem_gnss_nmea_data_frame), 10, 4);
// static K_SEM_DEFINE(pvt_data_sem, 0, 1);
// static K_SEM_DEFINE(time_sem, 0, 1);
LOG_MODULE_REGISTER(gnss, LOG_LEVEL_INF);

static bool m_pvt_data_ready = false;

static struct nrf_modem_gnss_pvt_data_frame last_pvt;

static void print_fix_data(struct nrf_modem_gnss_pvt_data_frame *last_pvt)
{
    LOG_INF("Latitude:       %.06f\n", last_pvt->latitude);
    LOG_INF("Longitude:      %.06f\n", last_pvt->longitude);
    LOG_INF("Altitude:       %.01f m\n", (double)last_pvt->altitude);
    LOG_INF("Accuracy:       %.01f m\n", (double)last_pvt->accuracy);
    // LOG_INF("Speed:          %.01f m/s\n", (double)last_pvt->speed);
    // LOG_INF("Speed accuracy: %.01f m/s\n", (double)last_pvt->speed_accuracy);
    // LOG_INF("Heading:        %.01f deg\n", (double)last_pvt->heading);
    LOG_INF("Date:           %04u-%02u-%02u\n", last_pvt->datetime.year, last_pvt->datetime.month, last_pvt->datetime.day);
    LOG_INF("Time (UTC):     %02u:%02u:%02u.%03u\n", last_pvt->datetime.hour, last_pvt->datetime.minute, last_pvt->datetime.seconds, last_pvt->datetime.ms);
    // LOG_INF("PDOP:           %.01f\n", (double)last_pvt->pdop);
    // LOG_INF("HDOP:           %.01f\n", (double)last_pvt->hdop);
    // LOG_INF("VDOP:           %.01f\n", (double)last_pvt->vdop);
    // LOG_INF("TDOP:           %.01f\n", (double)last_pvt->tdop);
}

static void gnss_event_handler(int event)
{
    int retval, num_satellites;
    struct nrf_modem_gnss_nmea_data_frame nmea_data;

    switch (event)
    {
    case NRF_MODEM_GNSS_EVT_PVT:
        // LOG_INF("Searching...");
        num_satellites = 0;
		for (int i = 0; i < 30 ; i++) {
			if (last_pvt.sv[i].signal != 0) {
				LOG_INF("sv: %d, cn0: %d, signal: %d", last_pvt.sv[i].sv, last_pvt.sv[i].cn0, last_pvt.sv[i].signal);
				num_satellites++;
			}
		}
		LOG_INF("Searching. Current satellites: %d", num_satellites);
        retval = nrf_modem_gnss_read(&last_pvt, sizeof(last_pvt), NRF_MODEM_GNSS_DATA_PVT);

        if (retval) {
			LOG_ERR("nrf_modem_gnss_read failed, err %d", retval);
			return;
		}

        m_pvt_data_ready = true;
        
        break;

    case NRF_MODEM_GNSS_EVT_FIX:

        LOG_INF("--------------------\n");
        LOG_INF("      GNSS FIX      \n");
        LOG_INF("--------------------\n");
        LOG_INF("Time to fox %lld\n", k_uptime_get() / 1000);

        break;

    case NRF_MODEM_GNSS_EVT_NMEA:

        retval = nrf_modem_gnss_read(&nmea_data, sizeof(struct nrf_modem_gnss_nmea_data_frame), NRF_MODEM_GNSS_DATA_NMEA);
        if (retval == 0)
        {
            retval = k_msgq_put(&nmea_queue, &nmea_data, K_NO_WAIT);
        }

        break;

    case NRF_MODEM_GNSS_EVT_AGNSS_REQ:
        // #if !defined(CONFIG_GNSS_SAMPLE_ASSISTANCE_NONE)
        //         retval = nrf_modem_gnss_read(&last_agnss,
        //                                      sizeof(last_agnss),
        //                                      NRF_MODEM_GNSS_DATA_AGNSS_REQ);
        //         if (retval == 0)
        //         {
        //             k_work_submit_to_queue(&gnss_work_q, &agnss_data_get_work);
        //         }
        // #endif /* !CONFIG_GNSS_SAMPLE_ASSISTANCE_NONE */

        LOG_INF("Requested ANGSS, supplying coordianted for Veldhoven\n");

        break;

    default:
        LOG_INF("Unknown GNSS event: %d\n", event);
        break;
    }
}

int gnss_init_and_start(void)
{
    
    /* Enable GNSS. */
    if (lte_lc_func_mode_set(LTE_LC_FUNC_MODE_ACTIVATE_GNSS) != 0)
    {
        LOG_ERR("Failed to activate GNSS functional mode");
        return -1;
    }

    /* Configure GNSS. */
    if (nrf_modem_gnss_event_handler_set(gnss_event_handler) != 0)
    {
        LOG_ERR("Failed to set GNSS event handler");
        return -1;
    }

    /* Delete cached data */
    uint32_t delete_mask;

    delete_mask = NRF_MODEM_GNSS_DELETE_EPHEMERIDES |
                  NRF_MODEM_GNSS_DELETE_ALMANACS |
                  NRF_MODEM_GNSS_DELETE_IONO_CORRECTION_DATA |
                  NRF_MODEM_GNSS_DELETE_LAST_GOOD_FIX |
                  NRF_MODEM_GNSS_DELETE_GPS_TOW |
                  NRF_MODEM_GNSS_DELETE_GPS_WEEK |
                  NRF_MODEM_GNSS_DELETE_UTC_DATA;

    if (nrf_modem_gnss_nv_data_delete(delete_mask))
    {
        LOG_ERR("Failed to delete GNSS cached data");
    }

    /* Enable all supported NMEA messages. */
    uint16_t nmea_mask = NRF_MODEM_GNSS_NMEA_RMC_MASK |
                         NRF_MODEM_GNSS_NMEA_GGA_MASK |
                         NRF_MODEM_GNSS_NMEA_GLL_MASK |
                         NRF_MODEM_GNSS_NMEA_GSA_MASK |
                         NRF_MODEM_GNSS_NMEA_GSV_MASK;

    if (nrf_modem_gnss_nmea_mask_set(nmea_mask) != 0)
    {
        LOG_ERR("Failed to set GNSS NMEA mask");
        return -1;
    }

    /* Make QZSS satellites visible in the NMEA output. */
    if (nrf_modem_gnss_qzss_nmea_mode_set(NRF_MODEM_GNSS_QZSS_NMEA_MODE_CUSTOM) != 0)
    {
        LOG_WRN("Failed to enable custom QZSS NMEA mode");
    }

    struct nrf_modem_gnss_agnss_data_location location;

    // A-GNSS by providing the current location a-head
    // Entering coordinated for Veldhoven found here
    // https://www.mijncoordinaten.nl/coordinates/70475-veldhoven

    location.latitude = 51.4176337f; /* Best estimate within maximum limit of 1800 km. */
    location.longitude = 5.4060209f; /* Best estimate within maximum limit of 1800 km. */
    location.altitude = 23.68f;      /* Actual altitude of the device in meters. */

    location.unc_semimajor = 127;   /* Uncertainty, semi-major. Range 0...127 or 255. */
    location.unc_semiminor = 127;   /* Uncertainty, semi-minor. Range 0...127 or 255. */
    location.orientation_major = 0; /* Set to 0 if unc_semimajor and unc_semiminor are identical values. */
    location.unc_altitude = 0;      /* Uncertainty, altitude. Range 0...127 or 255. */
    location.confidence = 100;      /* Set to 100 for maximum confidence. */

    if (nrf_modem_gnss_agnss_write(&location, sizeof(location), NRF_MODEM_GNSS_AGNSS_LOCATION))
    {
        LOG_INF("Error setting location assistance\n");
    }

    /* This use case flag should always be set. */
    // Set low accuracy mode to get a faster fix
    // uint8_t use_case = NRF_MODEM_GNSS_USE_CASE_MULTIPLE_HOT_START | NRF_MODEM_GNSS_USE_CASE_LOW_ACCURACY;
    uint8_t use_case = NRF_MODEM_GNSS_USE_CASE_LOW_ACCURACY;

    if (nrf_modem_gnss_use_case_set(use_case) != 0)
    {
        LOG_WRN("Failed to set GNSS use case");
    }

    /* Default to no power saving. */
    uint8_t power_mode = NRF_MODEM_GNSS_PSM_DISABLED;

    if (nrf_modem_gnss_power_mode_set(power_mode) != 0)
    {
        LOG_ERR("Failed to set GNSS power saving mode");
        return -1;
    }

    /* Default to continuous tracking. */
    // uint16_t fix_retry    = 0;
    // uint16_t fix_interval = 1;

    if (nrf_modem_gnss_fix_retry_set(CONFIG_GNSS_PERIODIC_TIMEOUT) != 0)
    {
        LOG_ERR("Failed to set GNSS fix retry");
        return -1;
    }

    if (nrf_modem_gnss_fix_interval_set(CONFIG_GNSS_PERIODIC_INTERVAL) != 0)
    {
        LOG_ERR("Failed to set GNSS fix interval");
        return -1;
    }

    if (nrf_modem_gnss_start() != 0)
    {
        LOG_ERR("Failed to start GNSS");
        return -1;
    }

    return 0;
}

void gnss_process(void)
{
    bool p = false;

    if (m_pvt_data_ready)
    {
        m_pvt_data_ready = false;
        // print_fix_data(&last_pvt);
        p = true;
    }

    struct nrf_modem_gnss_nmea_data_frame nmea_data;

    int retval = k_msgq_get(&nmea_queue, &nmea_data, K_NO_WAIT);
    while (!retval)
    {
        // LOG_INF("NMEA Sentense %s", nmea_data.nmea_str);
        retval = k_msgq_get(&nmea_queue, &nmea_data, K_NO_WAIT);
        p = true;
    }
    if (p)
        LOG_INF("----------");
}