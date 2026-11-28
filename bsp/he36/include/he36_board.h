/*
 * HE36 Reloaded - board pin inventory.
 *
 * This table is the single place where electrical knowledge about the board is
 * written down, and every entry carries an evidence grade:
 *
 *   VERIFIED  - confirmed on this board by measurement or by documentation.
 *   PROBABLE  - derived from the HE30 v0.28 firmware sources / multimeter
 *               tracing of the related HE30 board; not yet re-measured on the
 *               HE36 under repair.
 *   UNKNOWN   - documented role, but no trustworthy pin assignment yet.
 *
 * Phase 1 never drives any of these nets. Keeping them as data instead of code
 * means the inventory can be reviewed, printed and tested without touching
 * hardware.
 */
#ifndef HE36_BOARD_H
#define HE36_BOARD_H

#include <stdint.h>

typedef enum {
    HE36_EVIDENCE_UNKNOWN = 0,
    HE36_EVIDENCE_PROBABLE = 1,
    HE36_EVIDENCE_VERIFIED = 2
} he36_evidence_t;

typedef struct {
    const char *net;       /* silkscreen / net name, never invented */
    char        port;      /* 'A'..'D' */
    uint8_t     pin;       /* 0..15 */
    const char *role;
    he36_evidence_t evidence;
} he36_pin_desc_t;

typedef struct {
    const he36_pin_desc_t *pins;
    unsigned count;
    unsigned key_count;
    unsigned channel_count;
    unsigned bank_count;
    unsigned bar_led_count;
} he36_board_desc_t;

extern const he36_pin_desc_t he36_pins[];
extern const unsigned he36_pin_count;
extern const he36_board_desc_t he36_board;

void board_init(void);

/* Returns NULL when the pin is absent from the inventory. */
const he36_pin_desc_t *he36_board_find(char port, uint8_t pin);

#endif /* HE36_BOARD_H */
