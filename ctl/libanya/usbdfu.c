#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <lilirecovery.h>
#include "compiler.h"
#include "usbdfu.h"
#include "log.h"

#define ANYA_IBOOT_FLAG (1 << 6)

// Slower targets like M8 (SEP) might actually hit 1s timeout
#define ANYA_USB_TIMEOUT        (2000)

#define DFU_MAX_PACKET_SIZE     0x800
#define ANYA_MAX_PACKET_SIZE    0x8000

enum {
    DFU_DETACH = 0,
    DFU_DNLOAD,
    DFU_UPLOAD,
    DFU_GETSTATUS,
    DFU_CLR_STATUS,
    DFU_GETSTATE,
    DFU_ABORT,
    ANYA_DECRYPT_KBAG,
    ANYA_CLEAR_KBAG,
    ANYA_REBOOT,
    ANYA_PING_SEP
};

struct anya_usbdfu_device {
    irecv_client_t  conn;
    uint16_t        cpid;
    uint8_t         cpfm;
    uint64_t        ecid;
    void           *io_buffer;
};

typedef struct __attribute__((packed)) {
#define ANYA_MAGIC  'ANYA'
    uint32_t magic;
    uint32_t kbag_count;
#define AnyaPacketFlagDecrypted (1 << 0)
#define AnyaPacketFlagSEP       (1 << 1)
    uint32_t flags;
    uint32_t reserved;
} anya_packet_hdr_t;

#define KBAG_MAX_COUNT  ((ANYA_MAX_PACKET_SIZE - sizeof(anya_packet_hdr_t)) / KBAG_SIZE)
#define MIN(x, y)       (x < y ? x : y)

EXPORT anya_error_t anya_usbdfu_open(anya_usbdfu_device_t **dev, uint64_t ecid) {
    int tr_ret = -1;
    irecv_error_t irecv_ret = -1;
    anya_error_t error = ANYA_E_SUCCESS;
    irecv_client_t client = NULL;
    anya_usbdfu_device_t *new_dev = NULL;
    void *io_buffer = NULL;

    if ((irecv_ret = irecv_open_with_ecid(&client, ecid)) != IRECV_E_SUCCESS) {
        if (irecv_ret == IRECV_E_NO_DEVICE || irecv_ret == IRECV_E_UNABLE_TO_CONNECT) {
            return ANYA_E_NO_DEVICE;
        } else {
            return ANYA_E_UNKNOWN_ERROR;
        }
    }

    const struct irecv_device_info *info = irecv_get_device_info(client);

    int mode;
    if ((irecv_ret = irecv_get_mode(client, &mode)) != IRECV_E_SUCCESS) {
        error = ANYA_E_UNKNOWN_ERROR;
        goto out_failure;
    }

    if (mode != IRECV_K_DFU_MODE || !(info->ibfl & ANYA_IBOOT_FLAG)) {
        error = ANYA_E_NOT_ANYA_DEVICE;
        goto out_failure;
    }

    if ((tr_ret = irecv_usb_control_transfer(client, 0x21, ANYA_CLEAR_KBAG, 0, 0, NULL, 0, ANYA_USB_TIMEOUT)) != 0) {
        error = tr_ret == IRECV_E_TIMEOUT ? ANYA_E_TIMEOUT : ANYA_E_USB_ERROR;
        goto out_failure;
    }

    new_dev = malloc(sizeof(anya_usbdfu_device_t));
    if (!new_dev) {
        error = ANYA_E_OUT_OF_MEMORY;
        goto out_failure;
    }

    io_buffer = malloc(ANYA_MAX_PACKET_SIZE);
    if (!io_buffer) {
        error = ANYA_E_OUT_OF_MEMORY;
        goto out_failure;
    }

    new_dev->conn = client;
    new_dev->cpid = info->cpid;
    new_dev->cpfm = info->cpfm;
    new_dev->ecid = info->ecid;
    new_dev->io_buffer = io_buffer;

    *dev = new_dev;

    return ANYA_E_SUCCESS;

out_failure:
    free(new_dev);
    free(io_buffer);
    irecv_close(client);

    *dev = NULL;

    return error;
}

EXPORT void anya_usbdfu_print_device(anya_usbdfu_device_t *dev) {
    fprintf(
        stderr,
        SEQ_BOLD "CPID:" SEQ_RESET "%04X " SEQ_BOLD "CPFM:" SEQ_RESET "%02X " SEQ_BOLD "ECID:" SEQ_RESET "%016llX\n",
        dev->cpid,
        dev->cpfm,
        dev->ecid
    );
}

EXPORT anya_error_t anya_usbdfu_quiesce(anya_usbdfu_device_t **dev) {
    irecv_close((*dev)->conn);
    free((*dev)->io_buffer);
    free(*dev);

    *dev = NULL;

    return ANYA_E_SUCCESS;
}

EXPORT anya_error_t anya_usbdfu_ping_sep(anya_usbdfu_device_t *dev, bool *res) {
    int tr_ret;

    if ((tr_ret = irecv_usb_control_transfer(dev->conn, 0xA1, ANYA_PING_SEP, 0, 0, (unsigned char *)res, sizeof(*res), ANYA_USB_TIMEOUT)) != sizeof(*res)) {
        return tr_ret == IRECV_E_TIMEOUT ? ANYA_E_TIMEOUT : ANYA_E_USB_ERROR;
    }

    return ANYA_E_SUCCESS;
}

static int dfu_send_data(anya_usbdfu_device_t *dev, uint8_t *data, size_t size) {
    int tr_ret;
    size_t index = 0;

    while (index != size) {
        size_t amount = MIN(DFU_MAX_PACKET_SIZE, size - index);

        if ((tr_ret = irecv_usb_control_transfer(dev->conn, 0x21, DFU_DNLOAD, 0, 0, data + index, amount, ANYA_USB_TIMEOUT)) != amount) {
            return tr_ret == IRECV_E_TIMEOUT ? ANYA_E_TIMEOUT : ANYA_E_USB_ERROR;
        }

        index += amount;
    }

    return index;
}

EXPORT anya_error_t anya_usbdfu_decrypt(anya_usbdfu_device_t *dev, uint8_t kbags[], uint8_t keys[], size_t count, bool sep) {
    int tr_ret;
    off_t offset = 0;

    while (count != 0) {
        size_t curr_count = MIN(count, KBAG_MAX_COUNT);
        uint8_t *curr_kbags = kbags + offset * KBAG_SIZE;
        uint8_t *curr_keys = keys + offset * KBAG_SIZE;

        anya_packet_hdr_t *packet = dev->io_buffer;

        packet->magic = ANYA_MAGIC;
        packet->kbag_count = curr_count;
        packet->flags = sep ? AnyaPacketFlagSEP : 0;
        packet->reserved = 0;

        memcpy(packet + 1, curr_kbags, curr_count * KBAG_SIZE);

        size_t packet_size = sizeof(anya_packet_hdr_t) + curr_count * KBAG_SIZE;

        if ((tr_ret = dfu_send_data(dev, dev->io_buffer, packet_size)) != packet_size) {
            return tr_ret;
        }

        if ((tr_ret = irecv_usb_control_transfer(dev->conn, 0xA1, ANYA_DECRYPT_KBAG, 0, 0, dev->io_buffer, packet_size, ANYA_USB_TIMEOUT)) != packet_size) {
            return tr_ret == IRECV_E_TIMEOUT ? ANYA_E_TIMEOUT : ANYA_E_USB_ERROR;
        }

        if (packet->magic != ANYA_MAGIC) {
            return ANYA_E_HANDLER_ERROR;
        }

        if (packet->kbag_count != curr_count) {
            return ANYA_E_HANDLER_ERROR;
        }

        if (!(packet->flags & AnyaPacketFlagDecrypted)) {
            return ANYA_E_HANDLER_ERROR;
        }

        memcpy(curr_keys, packet + 1, curr_count * KBAG_SIZE);

        offset += curr_count;
        count -= curr_count;
    }

    return ANYA_E_SUCCESS;
}

EXPORT anya_error_t anya_usbdfu_reboot(anya_usbdfu_device_t *dev) {
    irecv_usb_control_transfer(dev->conn, 0x21, ANYA_REBOOT, 0, 0, NULL, 0, ANYA_USB_TIMEOUT);
    return ANYA_E_SUCCESS;
}

static int _anya_usbdfu_open_wrapper(void **dev, void *ecid, bool *has_sep) {
    anya_error_t error = -1;
    anya_usbdfu_device_t *_dev = NULL;
    uint64_t _ecid = (uint64_t)ecid;

    if ((error = anya_usbdfu_open(&_dev, _ecid)) != ANYA_E_SUCCESS) {
        ANYA_ERROR("failed to connect - %s", anya_strerror(error));
        return -1;
    }

    if ((error = anya_usbdfu_ping_sep(_dev, has_sep)) != ANYA_E_SUCCESS) {
        ANYA_ERROR("failed to check SEP availability - %s", anya_strerror(error));
        anya_usbdfu_quiesce(&_dev);
        return -1;
    }

    anya_usbdfu_print_device(_dev);

    *dev = _dev;

    return 0;
}

EXPORT anya_backend_t anya_usbdfu_backend = {
    (void *)_anya_usbdfu_open_wrapper,
    (void *)anya_usbdfu_quiesce,
    (void *)anya_usbdfu_decrypt
};
