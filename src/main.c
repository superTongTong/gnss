
#include <stdio.h>
#include <nrf_modem.h>
#include <modem/nrf_modem_lib.h>
#include "gnss.h"
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_ctrl.h> 


LOG_MODULE_REGISTER(main, LOG_LEVEL_INF);

int main(void) {
	LOG_INF("hello world!");
	int err;
	err = nrf_modem_lib_init();
	if (err) {
		LOG_ERR("Failed to initialize modem library, error: %d\n", err);
		return -1;
	}
	gnss_init_and_start();
	while (true) {
		gnss_process();
		// k_sleep(K_SECONDS(60));  // Give time for log processing
        LOG_PROCESS();  // Force log processing
		k_sleep(K_MSEC(60));
	}
}