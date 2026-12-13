#include <stdlib.h>
#include "compiler.h"
#include "astris.h"
#include "jtag.h"
#include "log.h"

struct anya_jtag_device {
    void *conn;
    void *bus;
};

EXPORT anya_error_t anya_jtag_open(anya_jtag_device_t **dev, const char *probe) {
    anya_error_t ret = -1;
    void *conn = NULL;
    void *bus = NULL;
    bool is_dfu = false;
    anya_jtag_device_t *new_dev = NULL;

    astris_api_early_init();

    if (astris_api_init() != 0) {
        goto out;
    }

    if (astris_explore(probe, &conn) != 0) {
        goto out;
    }

    if (astris_is_dfu(conn, &is_dfu) != 0) {
        goto out;
    }

    if (!is_dfu) {
        ANYA_ERROR("device is not in DFU");
        goto out;
    }

    if (astris_soc_get_system_bus(conn, &bus) != 0) {
        goto out;
    }

    new_dev = malloc(sizeof(anya_jtag_device_t));
    new_dev->conn = conn;
    new_dev->bus = bus;

    *dev = new_dev;

    ret = 0;

out:
    if (ret != 0 && conn) {
        astris_quiesce(&conn);
    }

    return ret;
}

EXPORT anya_error_t anya_jtag_quiesce(anya_jtag_device_t **dev) {
    astris_quiesce((*dev)->conn);
    free(*dev);

    *dev = NULL;

    return ANYA_E_SUCCESS;
}

EXPORT anya_error_t anya_jtag_decrypt(anya_jtag_device_t *dev, uint8_t kbags[], uint8_t keys[], size_t count, bool sep) {
    return -1;
}

static int _anya_jtag_open_wrapper(void **dev, void *probe, bool *has_sep) {
    int ret = -1;
    anya_jtag_device_t *_dev = NULL;

    ret = anya_jtag_open(&_dev, probe);
    if (ret != 0) {
        return ret;
    }

    *dev = _dev;
    *has_sep = true;

    ret = 0;

    return ret;
}

EXPORT anya_backend_t anya_jtag_backend = {
    (void *)_anya_jtag_open_wrapper,
    (void *)anya_jtag_quiesce,
    (void *)anya_jtag_decrypt
};
