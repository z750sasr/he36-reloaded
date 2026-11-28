/* HE36 independent RGB zones: PB15/SPI2 key LEDs and PB5/TIM3_CH2 bar.
 * Bar PWM route is documented in WCH RM v2.4 table 10-17. Electrical timing,
 * signal levels and actual LED models still require bench acceptance.
 */
#ifndef HE36_LED_STRIP_H
#define HE36_LED_STRIP_H
#include <stdint.h>

#define HE36_LED_KEY_COUNT 36u
#define HE36_LED_BAR_COUNT 5u
#define HE36_LED_KEY_PIXELS 40u /* four black tail pixels; never used for effects */
#define HE36_LED_BAR_PIXELS HE36_LED_BAR_COUNT
#define HE36_LED_PERIOD_TICKS 180u
#define HE36_LED_ZERO_TICKS 45u
#define HE36_LED_ONE_TICKS 115u
#define HE36_LED_RESET_US 320u
/* Two zero-duty pipeline slots leave the timer continuously low after DMA.
 * poll enforces >=320 us low before rearming; no reset-padding SRAM needed. */
#define HE36_LED_DMA_SLOTS(n) ((n) * 24u + 2u)
#define HE36_LED_SPI_BYTES_PER_PIXEL 12u
#define HE36_LED_SPI_DMA_BYTES (HE36_LED_KEY_PIXELS * HE36_LED_SPI_BYTES_PER_PIXEL)
#define HE36_LED_SPI_HZ 2250000u
#define HE36_LED_SPI_T0H_NS 444u
#define HE36_LED_SPI_T0L_NS 1333u
#define HE36_LED_SPI_T1H_NS 1333u
#define HE36_LED_SPI_T1L_NS 444u
#define HE36_LED_KEYS 0u
#define HE36_LED_BAR 1u
#define HE36_LED_RGB 0u
#define HE36_LED_GRB 1u

#ifndef HE36_LED_KEY_ORDER
#define HE36_LED_KEY_ORDER HE36_LED_GRB
#endif
#ifndef HE36_LED_BAR_ORDER
#define HE36_LED_BAR_ORDER HE36_LED_GRB
#endif
#ifndef HE36_LED_LEVEL
#define HE36_LED_LEVEL 100
#endif
#ifndef HE36_RGB_DIAGNOSTIC
#define HE36_RGB_DIAGNOSTIC 0
#endif
/* Conservative hard cap: <=32/255/channel, <=96 summed RGB units/pixel.
 * This bounds PWM duty, not measured current (LED silicon/rail unknown). */
#ifndef HE36_LED_CHANNEL_CAP
#define HE36_LED_CHANNEL_CAP 32u
#endif

typedef struct { uint8_t r, g, b; } he36_led_rgb_t;

/* Pure helpers, shared by firmware and host regression tests. */
uint32_t he36_led_timer_hz(uint32_t hclk, uint32_t cfgr0, unsigned apb2);
void he36_led_encode_pixel(uint8_t out[24], he36_led_rgb_t color,
                           unsigned order, uint8_t one_ticks);
void he36_led_encode_spi_pixel(uint8_t out[12], he36_led_rgb_t color, unsigned order);
void he36_led_diagnostic_frame(uint32_t step, he36_led_rgb_t keys[HE36_LED_KEY_COUNT],
                                he36_led_rgb_t bar[HE36_LED_BAR_COUNT]);

/* Nonblocking: setters replace RAM shadow colors; show queues latest state.
 * poll services DMA completion and encodes at most ONE pixel per call.
 * No interrupt masking, waits, heap allocation, or callbacks from IRQs.
 * A setter during DMA cannot alter the active waveform. */
void he36_led_init(void);
void he36_led_poll(void);
/* True when neither chain is emitting a clock-sensitive waveform. */
int he36_led_clock_change_safe(void);
/* Default OFF: blank until host configuration, and blank on suspend/unplug.
 * Shadow colors are retained; only encoded output is gated. */
void he36_led_set_power(unsigned enabled);
void he36_led_set_keys(const he36_led_rgb_t *colors, unsigned count);
void he36_led_set_bar(const he36_led_rgb_t *colors, unsigned count);
void he36_led_fill(he36_led_rgb_t color);
void he36_led_show(void);
void he36_led_show_keys(void);
void he36_led_show_bar(void);
uint32_t he36_led_frames(void);
uint32_t he36_led_errors(void);
/* Source-compatible aliases; these no longer bit-bang GPIO. */
void he36_led_bar_gpio_init(void);
void he36_led_show_bar_gpio(void);
#endif
