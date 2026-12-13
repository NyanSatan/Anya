#include <stdio.h>
#include <dlfcn.h>
#include <string.h>
#include <stdlib.h>
#include <sys/param.h>
#include "astris.h"
#include "log.h"

// ======================== Astris API ========================
// ============== nothing was stolen here, no no ==============

typedef struct AXconn_s AXconn_t;
typedef struct AXchip_s AXchip_t;
typedef struct AXdp_s AXdp_t;
typedef struct AXap_s AXap_t;
typedef uint64_t AXmemaddr_t;

typedef enum {
    PROBE_STAT_NONE = 0,
    PROBE_STAT_IDLE = 1,
    PROBE_STAT_BUSY = 2
} AXProbeStatus_t;

typedef struct {
    char           *probeName;
    AXProbeStatus_t probeStatus;
    /* ... */
} AXprobe_t;

AXconn_t *  (*AXconn_create)(void);
int         (*AXconn_destroy)(AXconn_t *info);
int         (*AXconn_connect)(AXconn_t *info, const char *host, int port, unsigned int flags);
int         (*AXjtag_explore)(AXconn_t *info, unsigned int flags);

const char *    (*AXconn_identify)(AXconn_t *info);
const char *    (*AXconn_identify_rev)(AXconn_t *info);

int     (*AXconn_probelist)(AXconn_t *info, const char *host, AXprobe_t **probelist, int *probecount);
void    (*AXconn_probelist_free)(AXprobe_t *probelist, int probecount);

int         (*AXchip_find_dap)(AXconn_t *conn, AXchip_t **dap);
int         (*AXchip_is_dfu)(AXchip_t *chip, bool *isdfu);
AXdp_t *    (*AXdp_fromchip)(AXchip_t *chip);
AXap_t *    (*AXap_system_bus)(AXdp_t *dp);

int (*AXmemap_read)(AXap_t *ap, AXmemaddr_t regaddr, uint32_t *regval);
int (*AXmemap_write)(AXap_t *ap, AXmemaddr_t regaddr, uint32_t regval);
int (*AXmemap_read64)(AXap_t *ap, AXmemaddr_t regaddr, uint64_t *regval);
int (*AXmemap_write64)(AXap_t *ap, AXmemaddr_t regaddr, uint64_t regval);
int (*AXmemap_readmemblock)(AXap_t *ap, AXmemaddr_t address, uint32_t *length, uint8_t *buffer);
int (*AXmemap_writememblock)(AXap_t *ap, AXmemaddr_t address, uint32_t *length, uint8_t *buffer);

const char *    (*AXversion_src_short_get)(void);
const char *    (*AXstrerror)(int astrisErr);
int             (*AXbooster_init_with_paths)(AXconn_t *conn, char *boosterpack_paths[], int len);

#define ASTRIS_ERR_OK           (0)
#define AXJTAG_EXPLORE_APONLY   (0x00000010)

// ==================== Astris API linking ====================

#define SOFT_LINK(handle, symbol, fail_label) \
    do { \
        symbol = dlsym(handle, #symbol); \
        if (!symbol) { \
            ANYA_WARNING("symbol %s was not found!", #symbol); \
            goto fail_label; \
        } \
    } while (0)

const char *ASTRIS_LIB_CANDIDATES[] = {
    "usr/local/lib/libastris-python-proxy.dylib",
    "AppleInternal/Library/Frameworks/Astris.framework/Astris",
    NULL
};

#define ASTRIS_ROOT_VAR     "ANYA_ASTRIS_ROOT"
#define DEFAULT_ASTRIS_ROOT "//"    // single slash doesn't work for some idiotic reason

char astris_root[MAXPATHLEN] = DEFAULT_ASTRIS_ROOT;
long astris_version = 0;

static char boosterpack_root[MAXPATHLEN] = { 0 };

int astris_api_init() {
    int ret = -1;
    char astris_lib[MAXPATHLEN] = { 0 };
    char *version = NULL;
    void *handle = NULL;

    for (int i = 0; ; i++) {
        const char *candidate = ASTRIS_LIB_CANDIDATES[i];
        if (!candidate) {
            ANYA_WARNING("couldn't open any Astris library");
            return -1;
        }

        snprintf(astris_lib, sizeof(astris_lib), "%s/%s", astris_root, candidate);

        handle = dlopen(astris_lib, RTLD_LAZY);
        if (handle) {
            break;
        }
    }

    SOFT_LINK(handle, AXconn_create, out);
    SOFT_LINK(handle, AXconn_destroy, out);
    SOFT_LINK(handle, AXconn_connect, out);
    SOFT_LINK(handle, AXjtag_explore, out);
    SOFT_LINK(handle, AXconn_identify, out);
    SOFT_LINK(handle, AXconn_identify_rev, out);

    SOFT_LINK(handle, AXchip_find_dap, out);
    SOFT_LINK(handle, AXchip_is_dfu, out);
    SOFT_LINK(handle, AXdp_fromchip, out);
    SOFT_LINK(handle, AXap_system_bus, out);

    SOFT_LINK(handle, AXmemap_read, out);
    SOFT_LINK(handle, AXmemap_write, out);
    SOFT_LINK(handle, AXmemap_read64, out);
    SOFT_LINK(handle, AXmemap_write64, out);
    SOFT_LINK(handle, AXmemap_readmemblock, out);
    SOFT_LINK(handle, AXmemap_writememblock, out);

    SOFT_LINK(handle, AXconn_probelist, out);
    SOFT_LINK(handle, AXconn_probelist_free, out);
    SOFT_LINK(handle, AXversion_src_short_get, out);
    SOFT_LINK(handle, AXstrerror, out);
    SOFT_LINK(handle, AXbooster_init_with_paths, out);

    version = strdup(AXversion_src_short_get());

    char *break_point = strchr(version, '.');
    if (!break_point) {
        /* for tags with major part only */
        break_point = strchr(version, 'b');
    }

    *break_point = '\0';

    char *stop = NULL;
    long version_num = strtol(version, &stop, 10);

    if (*stop != '\0') {
        ANYA_WARNING("failed to parse Astris version");
        goto out;
    }

    astris_version = version_num;

    strlcpy(boosterpack_root, astris_root, sizeof(boosterpack_root));

    ret = 0;

out:
    free(version);

    return ret;
}

int astris_api_early_init() {
    const char *astris_root_override = getenv(ASTRIS_ROOT_VAR);
    if (astris_root_override) {
        snprintf(astris_root, sizeof(astris_root), "/%s", astris_root_override);
    }

    return 0;
}

// ===================== Actual routines =====================

int astris_explore(const char *probe, void **conn) {
    int ret = -1;
    AXconn_t *_conn = NULL;

    /* if this starts with ':' Astris will destroy the string */
    char *_probe = strdup(probe);

    _conn = AXconn_create();
    if (!_conn) {
        ANYA_ERROR("failed to create Astris connection object");
        goto out;
    }

    char *boosterpack_paths[] = {
        boosterpack_root
    };

    /* gotta do it manually for custom Astris roots */
    AXbooster_init_with_paths(_conn, boosterpack_paths, 1);

    ret = AXconn_connect(_conn, _probe, 0, 0);
    if (ret != ASTRIS_ERR_OK) {
        ANYA_ERROR("cannot connect to Astris probe (%s)", AXstrerror(ret));
        goto out;
    }

    ret = AXjtag_explore(_conn, AXJTAG_EXPLORE_APONLY);
    if (ret < ASTRIS_ERR_OK) {
        ANYA_ERROR("cannot explore target (%s)", AXstrerror(ret));
        goto out;
    }

    *conn = _conn;
    ret = 0;

out:
    if (ret != 0 && _conn) {
        AXconn_destroy(_conn);
    }

    free(_probe);

    return ret;
}

void astris_quiesce(void **conn) {
    AXconn_destroy(*conn);
    *conn = NULL;
}

int astris_soc_get_system_bus(void *conn, void **bus) {
    int ret = -1;
    AXchip_t *dap = NULL;
    AXdp_t *dp = NULL;
    AXap_t *ap = NULL;

    ret = AXchip_find_dap(conn, &dap);
    if (ret != ASTRIS_ERR_OK) {
        ANYA_ERROR("AXchip_find_dap() failed (%s)", AXstrerror(ret));
        return ret;
    }

    /* XXX can these APIs fail? */
    dp = AXdp_fromchip(dap);
    ap = AXap_system_bus(dp);

    *bus = ap;

    return 0;
}

uint32_t astris_read32(void *bus, uint64_t addr) {
    uint32_t val = 0;
    AXmemap_read(bus, addr, &val);
    return val;
}

void astris_write32(void *bus, uint64_t addr, uint32_t val) {
    AXmemap_write(bus, addr, val);
}

void astris_read_many(void *bus, uint64_t addr, void *buf, uint32_t len) {
    AXmemap_readmemblock(bus, addr, &len, buf);
}

void astris_write_many(void *bus, uint64_t addr, void *buf, uint32_t len) {
    AXmemap_writememblock(bus, addr, &len, buf);
}

int astris_is_dfu(void *conn, bool *is_dfu) {
    int ret = -1;
    AXchip_t *dap = NULL;

    ret = AXchip_find_dap(conn, &dap);
    if (ret != ASTRIS_ERR_OK) {
        ANYA_ERROR("AXchip_find_dap() failed (%s)", AXstrerror(ret));
        return ret;
    }

    ret = AXchip_is_dfu(dap, is_dfu);
    if (ret != ASTRIS_ERR_OK) {
        ANYA_ERROR("failed to query DFU status (%s)", AXstrerror(ret));
        return ret;
    }

    return 0;
}

int astris_soc_identify(void *conn, char **soc, char **rev) {
    int ret = -1;

    const char *_soc = AXconn_identify(conn);

    if (!_soc) {
        ANYA_ERROR("cannot identify SoC");
        goto out;
    }

    const char *_rev = NULL;
    bool tried = false;

    while (true) {
        _rev = AXconn_identify_rev(conn);

        if (!_rev) {
            if (!tried) {
                /* if we failed to detect revision, try to explore target further */
                ret = AXjtag_explore(conn, 0);
                if (ret < ASTRIS_ERR_OK) {
                    ANYA_ERROR("cannot re-explore target (%s)", AXstrerror(ret));
                    goto out;
                }

                tried = true;
                continue;

            } else {
                ANYA_ERROR("cannot identify SoC revision");
                goto out;
            }
        }

        break;
    }

    *soc = strdup(_soc);
    *rev = strdup(_rev);

    ret = 0;

out:
    return ret;
}

/* Later Dawn Astris added another field to AXprobe struct */
#define ASTRIS_VERSION_USBC_PROBE_THRESHOLD (2400)

/* XXX will break on 32-bit CPUs, but do we care? */
#define PROBE_AT_IDX(arr, idx) \
    ((AXprobe_t *)((void *)arr + idx * (astris_version > ASTRIS_VERSION_USBC_PROBE_THRESHOLD ? 24 : 16)))

int astris_probe_pick(char **probe) {
    int ret = -1;
    AXconn_t  *conn = NULL;
    AXprobe_t *probes = NULL;

    conn = AXconn_create();
    if (!conn) {
        ANYA_ERROR("failed to create Astris connection object");
        goto fail;
    }

    int count = 0;
    int astris_ret = AXconn_probelist(conn, NULL, &probes, &count);
    if (astris_ret != ASTRIS_ERR_OK) {
        ANYA_ERROR("cannot get probe list (%s)", AXstrerror(ret));
        goto fail;
    }

    if (!count) {
        ANYA_ERROR("no Astris probes connected!");
        goto fail;
    }

    int idx = -1;

    if (count == 1) {
        idx = 0;
        goto out;
    }

    while (1) {
        ANYA_INFO("Select probe from the list below:");

        for (int i = 0; i < count; i++) {
            fprintf(stderr, "\t%c) %s%s\n", i + 'a', PROBE_AT_IDX(probes, i)->probeName, PROBE_AT_IDX(probes, i)->probeStatus == PROBE_STAT_BUSY ? " [Busy]" : "");
        }

        char c = getchar();
        int _idx = c - 'a';

        if (c < 'a' || _idx >= count) {
            ANYA_WARNING("option out of range, try again\n");
            continue;
        }

        idx = _idx;
        break;
    }

out:
    if (PROBE_AT_IDX(probes, idx)->probeStatus == PROBE_STAT_BUSY) {
        ANYA_ERROR("probe %s is busy\n", PROBE_AT_IDX(probes, idx)->probeName);
        goto fail;
    }

    *probe = strdup(PROBE_AT_IDX(probes, idx)->probeName);

    ret = 0;

fail:
    if (probes) {
        AXconn_probelist_free(probes, count);
    }

    if (conn) {
        AXconn_destroy(conn);
    }

    return ret;
}
