// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
#ifdef KERNEL
#error Simulation only
#endif
#ifdef __cplusplus
extern "C" {
#endif
uint64_t station_test_map(uint8_t *, uint32_t, uint32_t);
uint64_t station_test_alloc(uint8_t **, uint32_t);
void station_test_free(uint8_t *, uint64_t, uint32_t);
void station_test_refuse_tx(unsigned);
void station_test_refuse_rx(unsigned);
uint8_t *station_test_device(uint64_t, uint32_t);
int station_test_receive(uint8_t *, uint64_t, uint32_t, uint32_t);
int station_test_unmap(uint8_t *, uint64_t, uint32_t, uint32_t);
void station_test_drained(unsigned, unsigned, unsigned);
#ifdef __cplusplus
}
#endif
