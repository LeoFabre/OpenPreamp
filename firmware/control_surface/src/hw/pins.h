// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// ctrl_motherboard_smd_reordered/gpio_map.csv fait foi (tests/check_contract.py compare).
#define GP_I2C_SDA    0
#define GP_I2C_SCL    1
#define GP_VU0_DATA   2
#define GP_VU1_DATA   3
#define GP_VU2_DATA   4
#define GP_VU3_DATA   5
#define GP_MUX_SEL_A  6
#define GP_MUX_SEL_B  7
#define GP_MUX_SEL_C  8
#define GP_VU4_DATA   9
#define GP_CAN_TX     10
#define GP_CAN_RX     11
#define GP_TERM_IN    12
#define GP_TERM_OUT   13
#define GP_VU5_DATA   15
#define GP_MUX2_SEL_A 16
#define GP_MUX2_SEL_B 17
#define GP_MUX2_SEL_C 18
#define GP_TOGGLE_1   19
#define GP_TOGGLE_2   20
#define GP_TOGGLE_3   21
#define GP_TOGGLE_4   22
#define GP_POT_ADC0   26
#define GP_POT_BOOTH  27
#define GP_SENSE_5V   28
// Interne a la carte Pico : mode PWM du regulateur, moins d'ondulation sur la reference de l'ADC.
#define GPIO_SMPS_PS  23
