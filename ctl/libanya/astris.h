#ifndef ANYA_ASTRIS_H
#define ANYA_ASTRIS_H

#include <stdint.h>
#include <stdbool.h>
#include <sys/param.h>
#include "log.h"

#define ASTRIS_BINARY   "usr/local/bin/astris"

int astris_api_early_init();
int astris_api_init();

int astris_probe_pick(char **probe);

int  astris_explore(const char *probe, void **conn);
void astris_quiesce(void **conn);
int  astris_soc_get_system_bus(void *conn, void **bus);

int astris_soc_identify(void *conn, char **soc, char **rev);
int astris_is_dfu(void *conn, bool *is_dfu);

int astris_read32(void *bus, uint64_t addr, uint32_t *val);
int astris_write32(void *bus, uint64_t addr, uint32_t val);
int astris_read_many(void *bus, uint64_t addr, void *buf, uint32_t len);
int astris_write_many(void *bus, uint64_t addr, void *buf, uint32_t len);

#define BUS_ACCESS_WRAP(_expr, _addr, _label) \
    do { if ((_expr) != 0) { ANYA_ERROR("%s: bus access failure @ 0x%016llx", __FUNCTION__, _addr); goto _label; } } while(0)

#define READ32(_addr, _dst, _label) \
    BUS_ACCESS_WRAP(astris_read32(bus, _addr, _dst), _addr, _label)

#define WRITE32(_addr, _val, _label) \
    BUS_ACCESS_WRAP(astris_write32(bus, _addr, _val), _addr, _label)

#define READ_MANY(_addr, _buf, _len, _label) \
    BUS_ACCESS_WRAP(astris_read_many(bus, _addr, _buf, _len), _addr, _label)

#define WRITE_MANY(_addr, _buf, _len, _label) \
    BUS_ACCESS_WRAP(astris_write_many(bus, _addr, _buf, _len), _addr, _label)

extern long astris_version;
extern char astris_root[MAXPATHLEN];

#endif
