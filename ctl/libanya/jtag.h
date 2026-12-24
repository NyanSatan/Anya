#ifndef ANYA_JTAG_H
#define ANYA_JTAG_H

#include "anya.h"

typedef struct anya_jtag_device anya_jtag_device_t;

anya_error_t anya_jtag_open(anya_jtag_device_t **dev, const char *probe);
anya_error_t anya_jtag_quiesce(anya_jtag_device_t **dev);

anya_error_t anya_jtag_decrypt(anya_jtag_device_t *dev, uint8_t kbags[], uint8_t keys[], size_t count, bool sep);

#endif
