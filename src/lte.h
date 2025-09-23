#pragma once

#include "common.h"

void lte_init(void);
int lte_send_data(const void *request, size_t size, bool disconnect);
void lte_check_signal_quality(void);
