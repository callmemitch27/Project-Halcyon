#pragma once

#include "osd_shared.h"

#include <stdbool.h>

OSD_Result_t SerialNum_Initialize(void);
bool SerialNum_IsPresent(void);
const char *SerialNum_Get(void);
