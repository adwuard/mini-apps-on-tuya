/**
 * @file ak_leds.c
 * @brief 7x WS2812 chain over the official SPI pixel driver (see ak_leds.h).
 */

#include "ak_leds.h"

#include <string.h>

#include "tal_api.h"
#include "tkl_gpio.h"

#include "tdd_pixel_ws2812.h"
#include "tdd_pixel_type.h"
#include "tdl_pixel_dev_manage.h"
#include "tdl_pixel_color_manage.h"

#define AK_LEDS_DEVICE_NAME "ak_ws2812"
#define AK_LEDS_RESOLUTION  255U
#define AK_LEDS_MAX_LEVEL   48U

static bool           s_available;
static PIXEL_HANDLE_T s_pixels = NULL;
static PIXEL_COLOR_T  s_buf[AK_LEDS_COUNT];

/* Logical index -> physical position in the WS2812 chain. The board routes
 * the second row as a serpentine, so LED4 and LED6 are swapped on the wire
 * (user-verified on hardware). */
static const uint8_t CHAIN[AK_LEDS_COUNT] = {0, 1, 2, 5, 4, 3, 6};

static uint8_t cap(uint8_t v)
{
    return v > AK_LEDS_MAX_LEVEL ? AK_LEDS_MAX_LEVEL : v;
}

static void hue_to_rgb(int32_t hue, uint8_t level, uint8_t *r, uint8_t *g, uint8_t *b)
{
    int32_t steps  = (int32_t)AK_LEDS_HUE_STEPS;
    int32_t seg    = ((hue % steps) + steps) % steps;
    int32_t region = seg / 4;
    int32_t frac   = (seg % 4) * (int32_t)level / 4;
    uint8_t up     = (uint8_t)frac;
    uint8_t dn     = (uint8_t)((int32_t)level - frac);
    uint8_t rr = 0, gg = 0, bb = 0;
    switch (region) {
    case 0: rr = level; gg = up;  bb = 0;     break; /* R->Y */
    case 1: rr = dn;    gg = level; bb = 0;   break; /* Y->G */
    case 2: rr = 0;     gg = level; bb = up;  break; /* G->C */
    case 3: rr = 0;     gg = dn;    bb = level; break; /* C->B */
    case 4: rr = up;    gg = 0;     bb = level; break; /* B->M */
    default: rr = level; gg = 0;    bb = dn;  break; /* M->R */
    }
    *r = rr;
    *g = gg;
    *b = bb;
}

OPERATE_RET ak_leds_init(void)
{
    /* LED_PWR_EN: push-pull, high powers the chain through Q3/Q2. */
    TUYA_GPIO_BASE_CFG_T pwr_cfg = {
        .mode   = TUYA_GPIO_PUSH_PULL,
        .direct = TUYA_GPIO_OUTPUT,
        .level  = TUYA_GPIO_LEVEL_HIGH,
    };
    if (tkl_gpio_init(AK_PIN_LED_PWR_EN, &pwr_cfg) != OPRT_OK) {
        PR_WARN("leds: power pin init failed");
    }
    (void)tkl_gpio_write(AK_PIN_LED_PWR_EN, TUYA_GPIO_LEVEL_HIGH);

    static char name[] = AK_LEDS_DEVICE_NAME;
    PIXEL_DRIVER_CONFIG_T drv = {
        .port     = AK_WS2812_SPI_PORT,
        .line_seq = GRB_ORDER,
    };
    OPERATE_RET rt = tdd_ws2812_driver_register(name, &drv);
    if (rt != OPRT_OK) {
        PR_WARN("leds: ws2812 register failed: %d", rt);
        return rt;
    }
    rt = tdl_pixel_dev_find(AK_LEDS_DEVICE_NAME, &s_pixels);
    if (rt != OPRT_OK) {
        PR_WARN("leds: pixel dev find failed: %d", rt);
        return rt;
    }
    PIXEL_DEV_CONFIG_T dev = {
        .pixel_num        = AK_LEDS_COUNT,
        .pixel_resolution = AK_LEDS_RESOLUTION,
    };
    rt = tdl_pixel_dev_open(s_pixels, &dev);
    if (rt != OPRT_OK) {
        PR_WARN("leds: pixel dev open failed: %d", rt);
        return rt;
    }

    memset(s_buf, 0, sizeof(s_buf));
    s_available = true;
    return ak_leds_show();
}

bool ak_leds_available(void)
{
    return s_available;
}

void ak_leds_set(uint32_t index, uint8_t r, uint8_t g, uint8_t b)
{
    if (index >= AK_LEDS_COUNT) {
        return;
    }
    s_buf[index].red   = cap(r);
    s_buf[index].green = cap(g);
    s_buf[index].blue  = cap(b);
    s_buf[index].cold  = 0;
    s_buf[index].warm  = 0;
}

void ak_leds_hue_rgb(int32_t hue, uint8_t level, uint8_t *r, uint8_t *g, uint8_t *b)
{
    hue_to_rgb(hue, level, r, g, b);
}

void ak_leds_set_hue(uint32_t index, int32_t hue, uint8_t level)
{
    uint8_t r, g, b;
    hue_to_rgb(hue, level, &r, &g, &b);
    ak_leds_set(index, r, g, b);
}

void ak_leds_set_all(uint8_t r, uint8_t g, uint8_t b)
{
    for (uint32_t i = 0; i < AK_LEDS_COUNT; i++) {
        ak_leds_set(i, r, g, b);
    }
}

void ak_leds_clear(void)
{
    memset(s_buf, 0, sizeof(s_buf));
}

OPERATE_RET ak_leds_show(void)
{
    if (!s_available) {
        return OPRT_COM_ERROR;
    }
    OPERATE_RET rt;
    for (uint32_t i = 0; i < AK_LEDS_COUNT; i++) {
        TUYA_CALL_ERR_RETURN(tdl_pixel_set_single_color(s_pixels, CHAIN[i], 1U, &s_buf[i]));
    }
    rt = tdl_pixel_dev_refresh(s_pixels);
    return rt;
}
