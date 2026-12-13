#pragma once

#include "osd_shared.h"

void Firmware_SetFPGAVersion(uint8_t VersionMajor, uint8_t VersionMinor, uint8_t IsDebug);
/* True once the running FPGA core has reported its version (fwversion shows "0.0" until then). */
bool Firmware_HasFPGAVersion(void);
/* For the About screen. */
const char *Firmware_MCUVersion(void);
const char *Firmware_FPGAVersion(void);
const char *Firmware_ChromaticVersion(void);
OSD_Result_t Firmware_Initialize(void);
