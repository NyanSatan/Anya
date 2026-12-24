#include <stdlib.h>
#include <string.h>
#include "jtag_config.h"
#include "compiler.h"
#include "astris.h"
#include "jtag.h"
#include "log.h"

// ==================== Low level routines ====================

struct anya_jtag_device {
    char *soc;
    char *rev;
    void *conn;
    void *bus;
    jtag_config_t *cfg;
};

#define REQUIRE_NOERR(_expr, _label) \
    if ((_expr) != 0) { goto _label; }

/* DART defines are stolen from Asahi Linux */
#define DART_T8110_ENABLE_STREAMS       0xc00
#define DART_T8110_TCR_OFF              0x1000
#define DART_T8110_TCR_BYPASS_DAPF      (1 << 2)
#define DART_T8110_TCR_BYPASS_DART      (1 << 1)

static int _dart_set_bypass(void *bus, uint64_t dart, int sid) {
    uint64_t stream_reg_addr = dart + DART_T8110_ENABLE_STREAMS + 4 * (sid >> 5);
    uint64_t tcr_reg_addr = dart + DART_T8110_TCR_OFF + 4 * sid;

    uint32_t stream_reg;
    READ32(stream_reg_addr, &stream_reg, fail);

    WRITE32(stream_reg_addr, stream_reg | (1 << (sid & 0x1f)), fail);
    WRITE32(tcr_reg_addr, DART_T8110_TCR_BYPASS_DART | DART_T8110_TCR_BYPASS_DAPF, fail);

    return 0;

fail:
    return -1;
}

static int _clock_gate(void *bus, uint64_t gate, bool enable) {
    uint32_t val;
    READ32(gate, &val, fail);

    if (enable) {
        WRITE32(gate, val | 0xf, fail);

        do {
            READ32(gate, &val, fail);
        } while((val & 0xf0) != 0xf0);

    } else {
        WRITE32(gate, val & ~0xf, fail);

        do {
            READ32(gate, &val, fail);
        } while((val & 0xf0) == 0xf0);
    }

    return 0;

fail:
    return -1;
}

/* (almost) completely stolen from Pongo OS */
enum {
    kAESDecrypt = 0,
    kAESEncrypt
};

#define AES_KEY_GID 0x200
#define AES_KEY_256 0x20000000

enum {
    AES_OP_KEY   = 0x10000000,
    AES_OP_IV    = 0x20000000,
    AES_OP_DATA  = 0x50000000,
    AES_OP_FLAGS = 0x80000000,
};

enum {
    AES_FLAG_STOP = 0x04000000,
    AES_FLAG_INT  = 0x08000000,
};

enum {
    AES_BLOCK_START = 1,
    AES_BLOCK_STOP  = 2,
};

NORETURN static void panic(const char *str) {
    ANYA_ERROR("panic: %s", str);
    abort();
}

static int _aes_crypto_cmd(anya_jtag_device_t *dev, int op, int key, uint64_t input, uint64_t output, size_t len) {
    void *bus = dev->bus;

    uint64_t rAES_CTL  = dev->cfg->aes_base_addr + 0x008;
    uint64_t rAES_INT  = dev->cfg->aes_base_addr + 0x018;
    uint64_t rAES_PIPE = dev->cfg->aes_base_addr + 0x200;

    uint64_t src_addr = input;
    uint64_t dst_addr = output;
    uint32_t keyid, bits, encrypt, mode;

    switch (key & AES_KEY_GID) {
        case AES_KEY_GID:
            keyid = 2;
            break;

        default:
            panic("AES: unknown key");
    }

    switch (key & AES_KEY_256) {
        case AES_KEY_256:
            bits = 2;
            break;

        default:
            panic("AES: invalid key length");
    }

    switch (op) {
        case kAESEncrypt:
            encrypt = 1;
            break;

        case kAESDecrypt:
            encrypt = 0;
            break;
    }

    mode = 1;   // AES CBC

    uint32_t op_key = AES_OP_KEY | (keyid << 24) | (bits << 22) | (encrypt << 20) | (mode << 16);

    REQUIRE_NOERR( _clock_gate(dev->bus, dev->cfg->aes_clk_gate_addr, true), fail );

    // clear interrupts or smth
    WRITE32(rAES_INT, 0x20, fail);

    // start block
    WRITE32(rAES_CTL, AES_BLOCK_START, fail);

    // push key
    WRITE32(rAES_PIPE, op_key, fail);

    // push IV
    WRITE32(rAES_PIPE, AES_OP_IV, fail);

    WRITE32(rAES_PIPE, 0, fail);
    WRITE32(rAES_PIPE, 0, fail);
    WRITE32(rAES_PIPE, 0, fail);
    WRITE32(rAES_PIPE, 0, fail);

    // push data
    WRITE32(rAES_PIPE, AES_OP_DATA | (len & 0xfffff0), fail);

    WRITE32(rAES_PIPE, ((src_addr >> 16) & 0xff0000) | ((dst_addr >> 32) & 0xff), fail);

    WRITE32(rAES_PIPE, (uint32_t)src_addr, fail);

    WRITE32(rAES_PIPE, (uint32_t)dst_addr, fail);

    // do the thing
    WRITE32(rAES_PIPE, AES_OP_FLAGS | AES_FLAG_STOP | AES_FLAG_INT, fail);

    // wait for completion
    uint32_t int_;

    do {
        READ32(rAES_INT, &int_, fail);
    } while(!(int_ & 0x20));

    WRITE32(rAES_INT, 0x20, fail);

    // end block
    WRITE32(rAES_CTL, AES_BLOCK_STOP, fail);

    REQUIRE_NOERR( _clock_gate(dev->bus, dev->cfg->aes_clk_gate_addr, false), fail );

    return 0;

fail:
    return -1;
}

#define KBAG_PADDING        (0x10)
#define KBAGS_PER_ITERATION (ANYA_MAX_PACKET_SIZE / (KBAG_SIZE + KBAG_PADDING))

static const uint8_t zeroes[KBAG_PADDING] = { 0 };

static anya_error_t _anya_jtag_ap_decrypt(anya_jtag_device_t *dev, uint8_t kbags[], uint8_t keys[], size_t count) {
    void *bus = dev->bus;

    size_t idx = 0;         // KBAG/key index
    size_t left = count;    // KBAG/key amount left

    while (left) {
        /* amount of KBAGs for this decrypting iteration */
        size_t curr = (left < KBAGS_PER_ITERATION) ? left : KBAGS_PER_ITERATION;

#   define KBAG_DEVICE_ADDR(_local_idx) \
        (dev->cfg->loadaddr + (KBAG_SIZE + 0x10) * _local_idx)

#   define KBAG_INPUT_PTR(_global_idx, _local_idx) \
        (kbags + KBAG_SIZE * (_global_idx + _local_idx))

#   define KEY_OUTPUT_PTR(_global_idx, _local_idx) \
        (keys + KBAG_SIZE * (_global_idx + _local_idx))

        /* write KBAGs + their paddings */
        for (int i = 0; i < curr; i++) {
            WRITE_MANY(KBAG_DEVICE_ADDR(i), KBAG_INPUT_PTR(idx, i), KBAG_SIZE, fail);
            WRITE_MANY(KBAG_DEVICE_ADDR(i) + KBAG_SIZE, (void *)zeroes, KBAG_PADDING, fail);
        }

        /* run AES */
        REQUIRE_NOERR(
            _aes_crypto_cmd(dev, kAESDecrypt, AES_KEY_GID | AES_KEY_256, dev->cfg->loadaddr, dev->cfg->loadaddr, curr * (KBAG_SIZE + 0x10)),
            fail
        );

        /* read keys back */
        for (int i = 0; i < curr; i++) {
            READ_MANY(KBAG_DEVICE_ADDR(i), KEY_OUTPUT_PTR(idx, i), KBAG_SIZE, fail);
        }

        idx += curr;
        left -= curr;
    }

    return ANYA_E_SUCCESS;

fail:
    return ANYA_E_JTAG_ERROR;
}

#define SEP_AES_BLK (0x10)

#define SEP_AES_KEY (0x20A)

#define SEP_AES_CLK_REG		(0x4)
#define SEP_AES_CTL_REG		(0x8)
#define SEP_AES_STS_REG		(0xC)

#define SEP_AES_IN_ADDR		(0x40)
#define SEP_AES_IV_ADDR		(0x50)
#define SEP_AES_OUT_ADDR	(0x70)

static int _sep_decrypt_kbag(anya_jtag_device_t *dev, void *kbag, void *key) {
    void *bus = dev->bus;
    uint64_t sep_aes_base = dev->cfg->sep_aes_base_addr;

    /* set GID key */
    WRITE32(sep_aes_base + SEP_AES_CTL_REG, SEP_AES_KEY, fail);

    uint32_t iv[4] = { 0 };

    for (int i = 0; i < KBAG_SIZE / SEP_AES_BLK; i++) {
        /* load input portion */
        for (int x = 0; x < 4; x++) {
            WRITE32(
                sep_aes_base + SEP_AES_IN_ADDR + (x * sizeof(uint32_t)),
                *(uint32_t *)(kbag + SEP_AES_BLK * i + x * sizeof(uint32_t)),
                fail
            );
        }

        /* load IV */
        for (int x = 0; x < 4; x++) {
            WRITE32(
                sep_aes_base + SEP_AES_IV_ADDR + (x * sizeof(uint32_t)),
                iv[x],
                fail
            );
        }

        /* enable clock and wait */
        WRITE32(sep_aes_base + SEP_AES_CLK_REG, 0x1, fail);

        uint32_t sts;

        do {
            READ32(sep_aes_base + SEP_AES_STS_REG, &sts, fail);
        } while ((sts & 1) != 1);

        /* updating IV */
        memcpy(iv, kbag + SEP_AES_BLK * i, sizeof(iv));

        /* reading output */
        for (int x = 0; x < 4; x++) {
            READ32(
                sep_aes_base + SEP_AES_OUT_ADDR + (x * sizeof(uint32_t)),
                (key + SEP_AES_BLK * i + x * sizeof(uint32_t)),
                fail
            );
        }
    }

    return 0;

fail:
    return -1;
}

static anya_error_t _anya_jtag_sep_decrypt(anya_jtag_device_t *dev, uint8_t kbags[], uint8_t keys[], size_t count) {
    for (size_t i = 0; i < count; i++) {
        void *in  = kbags + (i * KBAG_SIZE);
        void *out = keys  + (i * KBAG_SIZE);

        if (_sep_decrypt_kbag(dev, in, out) != 0) {
            return ANYA_E_JTAG_ERROR;
        }
    }

    return ANYA_E_SUCCESS;
}

// ==================== High level routines ====================

EXPORT anya_error_t anya_jtag_decrypt(anya_jtag_device_t *dev, uint8_t kbags[], uint8_t keys[], size_t count, bool sep) {
    if (!sep) {
        return _anya_jtag_ap_decrypt(dev, kbags, keys, count);
    } else {
        return _anya_jtag_sep_decrypt(dev, kbags, keys, count);
    }
}

EXPORT anya_error_t anya_jtag_open(anya_jtag_device_t **dev, const char *probe) {
    anya_error_t ret = ANYA_E_UNKNOWN_ERROR;

    void *conn = NULL;
    void *bus = NULL;
    bool is_dfu = false;
    anya_jtag_device_t *new_dev = NULL;

    char *soc = NULL;
    char *rev = NULL;

    jtag_config_t *cfg = NULL;

    REQUIRE_NOERR( astris_api_early_init(), out );

    REQUIRE_NOERR( astris_api_init(), out );

    REQUIRE_NOERR( astris_explore(probe, &conn), out );

    REQUIRE_NOERR( astris_soc_identify(conn, &soc, &rev), out );

    for (int i = 0; i < config_num; i++) {
        if (strcmp(configs[i].soc, soc) == 0) {
            cfg = &configs[i];
        }
    }

    if (!cfg) {
        ANYA_ERROR("%s SoC is not supported", soc);
        goto out;
    }

    REQUIRE_NOERR( astris_is_dfu(conn, &is_dfu), out );

    if (!is_dfu) {
        ANYA_ERROR("device is not in DFU");
        goto out;
    }

    REQUIRE_NOERR( astris_soc_get_system_bus(conn, &bus), out );

    REQUIRE_NOERR( _dart_set_bypass(bus, cfg->sio_dart_addr, cfg->sio_dart_aes_mapper), out );

    new_dev = malloc(sizeof(anya_jtag_device_t));
    new_dev->soc = soc;
    new_dev->rev = rev;
    new_dev->conn = conn;
    new_dev->bus = bus;
    new_dev->cfg = cfg;

    *dev = new_dev;

    ret = ANYA_E_SUCCESS;

out:
    if (ret != ANYA_E_SUCCESS && conn) {
        astris_quiesce(&conn);
    }

    return ret;
}

static int _anya_jtag_open_wrapper(void **dev, void *probe, bool *has_sep) {
    int ret = -1;
    anya_jtag_device_t *_dev = NULL;

    ret = anya_jtag_open(&_dev, probe);
    if (ret != 0) {
        return ret;
    }

    /*
     * XXX this JTAG driver is only for newer platforms
     * where we cannot have AP debug without SEP
     */
    *has_sep = true;

    *dev = _dev;

    ret = 0;

    return ret;
}

EXPORT void anya_jtag_print_device(anya_jtag_device_t *dev) {
    fprintf(
        stderr,
        "Detected " SEQ_BOLD "%s %s" SEQ_RESET "\n",
        dev->soc,
        dev->rev
    );
}

EXPORT anya_error_t anya_jtag_quiesce(anya_jtag_device_t **dev) {
    free((*dev)->soc);
    free((*dev)->rev);

    astris_quiesce(&(*dev)->conn);

    free(*dev);

    *dev = NULL;

    return ANYA_E_SUCCESS;
}

EXPORT anya_backend_t anya_jtag_backend = {
    (void *)_anya_jtag_open_wrapper,
    (void *)anya_jtag_quiesce,
    (void *)anya_jtag_decrypt,
    (void *)anya_jtag_print_device
};
