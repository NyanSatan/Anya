#ifndef ANYA_ASTRIS_H
#define ANYA_ASTRIS_H

#include <stdint.h>
#include <stdbool.h>
#include <sys/param.h>

#define ASTRIS_BINARY   "usr/local/bin/astris"

int astris_api_early_init();
int astris_api_init();

int astris_probe_pick(char **probe);

int astris_explore(const char *probe, void **conn);
void astris_quiesce(void **conn);
int astris_soc_get_system_bus(void *conn, void **bus);

int astris_is_dfu(void *conn, bool *is_dfu);

uint32_t astris_read32(void *bus, uint64_t addr);
void astris_write32(void *bus, uint64_t addr, uint32_t val);
void astris_read_many(void *bus, uint64_t addr, void *buf, uint32_t len);
void astris_write_many(void *bus, uint64_t addr, void *buf, uint32_t len);

int astris_soc_identify(void *conn, char **soc, char **rev);

extern long astris_version;
extern char astris_root[MAXPATHLEN];

#endif
