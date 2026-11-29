// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdint.h>
typedef struct {uint32_t addr; unsigned type;} ip_addr_t;
#define IP_IS_V4(p) ((p)->type==0)
#define ip_addr_isany(p) (!(p)->addr)
