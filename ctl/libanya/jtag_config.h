#ifndef JTAG_CONFIG_H
#define JTAG_CONFIG_H

#include <stdint.h>

typedef struct {
    char soc[24];
    uint64_t loadaddr;
    uint64_t aes_base_addr;
    uint64_t aes_clk_gate_addr;
    uint64_t sio_dart_addr;
    uint8_t  sio_dart_aes_mapper;
    uint64_t sep_aes_base_addr;
} jtag_config_t;

static
jtag_config_t configs[] = {
    {
        "Coll",
        0x1FC07C000,
        0x2A500C000,
        0x2D07002A0,
        0x2A5004000,
        1,
        0x2A0B00000
    }
};

static const int config_num = sizeof(configs) / sizeof(*configs);

#endif
