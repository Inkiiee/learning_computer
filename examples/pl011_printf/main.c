#include <stdint.h>
#include <stdio.h>

enum {
    pl011_base = 0x09000000,
    uartdr = 0x00,
    uartfr = 0x18,
    uartlcr_h = 0x2c,
    uartcr = 0x30,
    tx_fifo_full = 1u << 5,
    word_length_8 = 3u << 5,
    uart_enable = 1u << 0,
    tx_enable = 1u << 8,
};

static volatile uint32_t *uart_reg(uintptr_t offset) {
    return (volatile uint32_t *)(pl011_base + offset);
}

static int uart_putc(char byte, FILE *stream) {
    (void)stream;
    while (*uart_reg(uartfr) & tx_fifo_full) {
    }
    *uart_reg(uartdr) = (uint8_t)byte;
    return (uint8_t)byte;
}

static FILE uart_stdout = FDEV_SETUP_STREAM(uart_putc, NULL, NULL, _FDEV_SETUP_WRITE);
FILE *const stdout = &uart_stdout;

int main(void) {
#ifdef EL0_SVC_DEMO
    register int value __asm__("x0");
    __asm__ volatile("svc #1" : "=r"(value) : : "x1", "memory");
#else
    const int value = 42;
#endif
    *uart_reg(uartcr) = 0;
    *uart_reg(uartlcr_h) = word_length_8;
    *uart_reg(uartcr) = uart_enable | tx_enable;
    return printf("value = %d\n", value) < 0;
}
