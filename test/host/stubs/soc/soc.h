// Host stub: register writes go to host_reg_write(), defined by the test.
#pragma once
#include <stdint.h>

void host_reg_write(uint32_t register_address, uint32_t value);

#define REG_WRITE(register_address, value) host_reg_write((register_address), (value))
