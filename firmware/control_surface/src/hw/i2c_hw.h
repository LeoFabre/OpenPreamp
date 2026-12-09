// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "../pure/link.h"

void i2c_hw_init(void);
// Tampon ou preparer la prochaine StatusFrame ; a publier avec i2c_hw_publish_status().
uint8_t* i2c_hw_status_buffer(void);
void i2c_hw_publish_status(void);
// Rend 1 et la derniere ecriture du maitre si une nouvelle est arrivee depuis le dernier appel.
int i2c_hw_take_rx(const uint8_t** data, size_t* len);
