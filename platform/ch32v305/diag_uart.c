/*
 * HE36 Reloaded - optional diagnostic console.
 *
 * USART1 on PA9 (TX) / PA10 (RX) at 115200 8N1. These pins are NOT verified as
 * free on the HE36 PCB, so the console is compiled out by default
 * (HE36_DIAG_UART=OFF) and every entry point becomes a no-op. When enabled it
 * is the only peripheral this phase drives.
 */
#include <stdarg.h>

#include "he36_regs.h"
#include "he36_platform.h"

#if HE36_DIAG_UART

#define HE36_DIAG_BAUD 115200u

static void gpio_af_pp(he36_gpio_regs_t *port, unsigned pin)
{
    if (pin < 8u) {
        uint32_t shift = pin * 4u;
        uint32_t cfg = port->CFGLR;
        cfg &= ~(0xFu << shift);
        cfg |= ((uint32_t)HE36_GPIO_AF_PP_50 << shift);
        port->CFGLR = cfg;
    } else {
        uint32_t shift = (pin - 8u) * 4u;
        uint32_t cfg = port->CFGHR;
        cfg &= ~(0xFu << shift);
        cfg |= ((uint32_t)HE36_GPIO_AF_PP_50 << shift);
        port->CFGHR = cfg;
    }
}

void he36_diag_init(void)
{
    /* USART1 lives on APB2; GPIOA on APB2 as well. */
    HE36_RCC->APB2PCENR |= (1u << 2) | (1u << 14); /* IOPAEN | USART1EN */

    gpio_af_pp(HE36_GPIOA, 9u);
    /* PA10 stays an input: this firmware never receives diagnostic bytes. */
    HE36_GPIOA->CFGHR = (HE36_GPIOA->CFGHR & ~(0xFu << 8)) |
                        ((uint32_t)HE36_GPIO_IN_FLOAT << 8);

    const unsigned prescaler = (HE36_RCC->CFGR0 & HE36_RCC_CFGR0_PPRE2_MASK) >> 11u;
    const uint32_t pclk2 = SystemCoreClock >> (prescaler < 4u ? 0u : prescaler - 3u);
    HE36_USART1->BRR = (pclk2 + (HE36_DIAG_BAUD / 2u)) / HE36_DIAG_BAUD;
    HE36_USART1->CTLR1 = HE36_USART_CTLR1_UE | HE36_USART_CTLR1_TE;
}

int he36_diag_putc(char c)
{
    uint32_t spins = 200000u;

    while ((HE36_USART1->STATR & HE36_USART_STATR_TXE) == 0u) {
        if (spins-- == 0u) {
            return -1;
        }
    }
    HE36_USART1->DATAR = (uint32_t)(uint8_t)c;
    return 0;
}

#else /* !HE36_DIAG_UART */

void he36_diag_init(void) { }
int he36_diag_putc(char c) { (void)c; return -1; }

#endif /* HE36_DIAG_UART */

void he36_diag_puts(const char *s)
{
    while (*s != '\0') {
        (void)he36_diag_putc(*s++);
    }
}

static void emit_uint(uint32_t value, uint32_t base, int width, char pad)
{
    char buf[12];
    int n = 0;

    if (value == 0u) {
        buf[n++] = '0';
    }
    while (value != 0u) {
        uint32_t digit = value % base;
        buf[n++] = (char)(digit < 10u ? ('0' + digit) : ('a' + digit - 10u));
        value /= base;
    }
    for (int i = n; i < width; i++) {
        (void)he36_diag_putc(pad);
    }
    while (n > 0) {
        (void)he36_diag_putc(buf[--n]);
    }
}

void he36_diag_printf(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    while (*fmt != '\0') {
        if (*fmt != '%') {
            (void)he36_diag_putc(*fmt++);
            continue;
        }
        fmt++;
        char pad = ' ';
        int width = 0;

        if (*fmt == '0') {
            pad = '0';
            fmt++;
        }
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10 + (*fmt - '0');
            fmt++;
        }
        while (*fmt == 'l' || *fmt == 'z') {
            fmt++;
        }
        switch (*fmt) {
        case 's': {
            const char *s = va_arg(ap, const char *);
            he36_diag_puts(s != NULL ? s : "(null)");
            break;
        }
        case 'c':
            (void)he36_diag_putc((char)va_arg(ap, int));
            break;
        case 'd': {
            int32_t v = (int32_t)va_arg(ap, int);
            if (v < 0) {
                (void)he36_diag_putc('-');
                emit_uint((uint32_t)(-v), 10u, width - 1, pad);
            } else {
                emit_uint((uint32_t)v, 10u, width, pad);
            }
            break;
        }
        case 'u':
            emit_uint(va_arg(ap, uint32_t), 10u, width, pad);
            break;
        case 'x':
            emit_uint(va_arg(ap, uint32_t), 16u, width, pad);
            break;
        case '%':
            (void)he36_diag_putc('%');
            break;
        default:
            (void)he36_diag_putc('%');
            (void)he36_diag_putc(*fmt != '\0' ? *fmt : '?');
            break;
        }
        if (*fmt != '\0') {
            fmt++;
        }
    }
    va_end(ap);
}
