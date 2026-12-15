/**
 * @file ak_leds.h
 * @brief 7x WS2812 RGB chain over the TuyaOpen SPI pixel driver.
 *
 * Data line is SPI1_MOSI = P4 (AK_WS2812_*), chain order GRB, power switch on
 * P18. Requires CONFIG_ENABLE_LEDS_PIXEL=y so tdd_pixel_ws2812 is compiled in.
 * Brightness is capped low: 7x full white would peak at ~255 mA.
 */

#ifndef AK_LEDS_H
#define AK_LEDS_H

#include <stdbool.h>
#include <stdint.h>

#include "ak_board_io.h"
#include "tuya_cloud_types.h"

#define AK_LEDS_COUNT AK_WS2812_COUNT

/** Register + open the chain and power it. On failure ak_leds_available()
 *  stays false and every setter no-ops. */
OPERATE_RET ak_leds_init(void);
bool        ak_leds_available(void);

/** Buffer one LED (0..AK_LEDS_COUNT-1) as 8-bit RGB; call ak_leds_show(). */
void ak_leds_set(uint32_t index, uint8_t r, uint8_t g, uint8_t b);

#define AK_LEDS_HUE_STEPS 24U
/** Buffer one LED from the 24-step colour wheel at `level` (pre-cap). */
void ak_leds_set_hue(uint32_t index, int32_t hue, uint8_t level);

/** Same wheel maths without touching the chain (for on-screen swatches). */
void ak_leds_hue_rgb(int32_t hue, uint8_t level, uint8_t *r, uint8_t *g, uint8_t *b);

void ak_leds_set_all(uint8_t r, uint8_t g, uint8_t b);
void ak_leds_clear(void);

/** Push the buffered colours to the chain. */
OPERATE_RET ak_leds_show(void);

#endif /* AK_LEDS_H */
