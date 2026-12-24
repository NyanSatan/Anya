#ifndef ANYA_USBDFU_H
#define ANYA_USBDFU_H

#include "anya.h"

typedef struct anya_usbdfu_device anya_usbdfu_device_t;

anya_error_t anya_usbdfu_open(anya_usbdfu_device_t **dev, uint64_t ecid);
anya_error_t anya_usbdfu_quiesce(anya_usbdfu_device_t **dev);

void anya_usbdfu_print_device(anya_usbdfu_device_t *dev);

anya_error_t anya_usbdfu_ping_sep(anya_usbdfu_device_t *dev, bool *res);

anya_error_t anya_usbdfu_decrypt(anya_usbdfu_device_t *dev, uint8_t kbags[], uint8_t keys[], size_t count, bool sep);

anya_error_t anya_usbdfu_reboot(anya_usbdfu_device_t *dev);

#endif
