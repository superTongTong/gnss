#pragma once

#include "common.h"

void lte_init(void);

void lte_obtain_time(void);

int lte_send_data(const void *request, size_t size, bool disconnect);