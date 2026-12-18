#ifndef ANYA_H
#define ANYA_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define KBAG_SIZE   (0x30)
#define ANYA_MAX_PACKET_SIZE    (0x8000)

typedef enum {
    ANYA_E_SUCCESS = 0,
    ANYA_E_OUT_OF_MEMORY = -66,
    ANYA_E_NO_DEVICE,
    ANYA_E_NOT_ANYA_DEVICE,
    ANYA_E_USB_ERROR,
    ANYA_E_TIMEOUT,
    ANYA_E_HANDLER_ERROR,
    ANYA_E_JTAG_ERROR,
    ANYA_E_UNKNOWN_ERROR
} anya_error_t;

typedef struct {
    int  (*open)(void **dev, void *arg, bool *has_sep);
    int  (*quiesce)(void **dev);
    int  (*decrypt)(void *dev, uint8_t kbags[], uint8_t keys[], size_t count, bool sep);
    void (*print)(void *dev);
} anya_backend_t;

extern anya_backend_t anya_usbdfu_backend;
extern anya_backend_t anya_jtag_backend;

const char *anya_strerror(anya_error_t error);

#endif
