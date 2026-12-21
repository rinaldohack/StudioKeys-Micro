/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) — StudioKEYS changes and the VST3 companion */
/* FM-1 UART1 as MIDI IN: PH8 -> input
 * channel 1 -> UART1 RX, 31250 baud, RX DMA into a ring, polled (no IRQ).
 * The MIDI parser is midi_uart.c. RX verified on hardware.
 *
 *   fm1_uart1_midi_init(ring, len)   len a power of two, ring aligned 16;
 *                                    before TIMER5 starts (PORTH RMW)
 *   fm1_uart1_rx_take()              bytes DMA'd since the last call
 */
#pragma once
#include <stdint.h>
#include "fm1_cc.h"

#define FM1_UT1_CON0   (*(volatile uint16_t *)0x12100u)
#define FM1_UT1_CON1   (*(volatile uint16_t *)0x12104u)
#define FM1_UT1_BAUD   (*(volatile uint16_t *)0x12108u)
#define FM1_UT1_OTCNT  (*(volatile uint32_t *)0x12110u)
#define FM1_UT1_RXSADR (*(volatile uint32_t *)0x1211Cu)
#define FM1_UT1_RXEADR (*(volatile uint32_t *)0x12120u)
#define FM1_UT1_RXCNT  (*(volatile uint32_t *)0x12124u)
#define FM1_UT1_HRXCNT (*(volatile uint16_t *)0x12128u)
#define FM1_UM_CLK_CON1  (*(volatile uint32_t *)0x10010u)   /* [11:10] UART clock: 1 = PLL48M */
#define FM1_UM_IOMAP2    (*(volatile uint32_t *)0x51024u)   /* input ch1 source [13:8] */
#define FM1_UM_IOMAP3    (*(volatile uint32_t *)0x51028u)   /* UT1: b7 fixed IO, [6:4] RX select */
#define FM1_UM_PH_DIR    (*(volatile uint32_t *)0x501C8u)
#define FM1_UM_PH_DIE    (*(volatile uint32_t *)0x501CCu)
#define FM1_UM_PH_PU     (*(volatile uint32_t *)0x501D0u)
#define FM1_UM_PH_PD     (*(volatile uint32_t *)0x501D4u)

/* Signal before the whole DMA ring fills: TIMER5 can defer UART service while
 * audio renders. With a 128-byte ring, 32-byte events leave 96 bytes of margin.
 * RXCNT is the event threshold, not the wrap address (wl82 SDK uart_dev.h). */
#define FM1_UART1_RX_FRAME 32u

/* The SMK-37's pin rule: PH8 is a matrix row and is never UART RX (docs/01-hardware.md: on the
 * SMK-37 the UART is transmit only). A device build with the DIN MIDI IN path on would drive it,
 * so refuse at build time: SKM_UART stays 0 on the device. (The host tests keep the function for
 * the FM-1 code they exercise.) */
#if SKM_UART && defined(SKM_ON_DEVICE)
#error "PH8 must never be UART RX on the SMK-37: SKM_UART stays 0 (MIDI OUT only)"
#endif

FM1_INLINE void fm1_uart1_midi_init(volatile uint8_t *ring, uint32_t len)
{
    FM1_UT1_CON0 = 0x3400u;                            /* off, pendings cleared */
    FM1_UT1_CON1 = 0;
    FM1_UM_CLK_CON1 = (FM1_UM_CLK_CON1 & ~(3u << 10)) | (1u << 10);
    FM1_UM_IOMAP3 &= ~0x80u;
    FM1_UM_IOMAP3 = (FM1_UM_IOMAP3 & ~0x70u) | (5u << 4);   /* UT1 RX = input ch 1 */
    FM1_UM_IOMAP2 = (FM1_UM_IOMAP2 & ~0x3F00u) | (49u << 8);/* ch 1 = PH8 */
    FM1_UM_PH_PD &= ~(1u << 8);
    FM1_UM_PH_DIE |= 1u << 8;
    FM1_UM_PH_DIR |= 1u << 8;
    FM1_UM_PH_PU |= 1u << 8;
    FM1_UT1_RXSADR = (uint32_t)(uintptr_t)ring;
    FM1_UT1_RXEADR = (uint32_t)(uintptr_t)ring + len;
    FM1_UT1_RXCNT = len < FM1_UART1_RX_FRAME ? len : FM1_UART1_RX_FRAME;
    FM1_UT1_BAUD = 48000000u / 31250u / 4u - 1u;       /* 383 */
    FM1_UT1_OTCNT = 60000u;
    __asm__ volatile("csync" ::: "memory");
    FM1_UT1_CON0 = 0x40u | 0x80u | 0x1000u | 0x400u;   /* RXDMA, RDC, clear R/OT; no IEs */
    __asm__ volatile("csync" ::: "memory");
    FM1_UT1_CON0 |= 1u;                                /* UTEN last */
}

/* Host tests replace these four accesses, not the drain policy or MIDI parser. */
#ifndef FM1_UART1_CON_READ
#define FM1_UART1_CON_READ() (FM1_UT1_CON0)
#define FM1_UART1_CON_WRITE(v) (FM1_UT1_CON0 = (uint16_t)(v))
#define FM1_UART1_COUNT_READ() (FM1_UT1_HRXCNT)
#define FM1_UART1_SYNC() __asm__ volatile("csync" ::: "memory")
#endif

FM1_INLINE uint32_t fm1_uart1_rx_take(void)
{
    /* AC79/wl82 SDK uartx_isr drains only RXPND (14) / OTPND (11). The
     * SDK does not consume HRXCNT outside an event. Its no-event value is not
     * specified as a new batch: replaying a retained count would move the
     * cursor beyond bytes actually written. No interrupt-enable bits are needed
     * here: this UART is polled from TIMER5, with its UART interrupts off.
     * Preserve the wl82 RDC -> csync -> combined clear -> HRXCNT sequence. */
    if (!(FM1_UART1_CON_READ() & 0x4800u))
        return 0;
    FM1_UART1_CON_WRITE(FM1_UART1_CON_READ() | 0x80u);
    FM1_UART1_SYNC();
    FM1_UART1_CON_WRITE(FM1_UART1_CON_READ() | 0x1400u);
    return FM1_UART1_COUNT_READ();
}

#ifdef SKM_ON_DEVICE
/* SMK-37 TRS MIDI OUT. UART1 TX is PC7. PH8 stays a matrix row, so this
 * never calls fm1_uart1_midi_init. Bytes are queued from the audio path
 * (midi_out_event) and DMA'd a few at a time from the same path.
 * fm1_time.h and fm1_gpio.h are already included on the device. */
#define FM1_UT1_TXADR  (*(volatile uint32_t *)0x12114u)
#define FM1_UT1_TXCNT  (*(volatile uint16_t *)0x12118u)

static uint8_t fm1_txq[64];
static uint8_t fm1_txbuf[8] __attribute__((aligned(4)));
static uint32_t fm1_tx_w, fm1_tx_r, fm1_tx_until;

static void fm1_uart1_tx_init(void)
{
    FM1_UM_CLK_CON1 = (FM1_UM_CLK_CON1 & ~(3u << 10)) | (1u << 10);
    FM1_UM_IOMAP3 &= ~0x80u;                              /* UT1 through the crossbar */
    FM1_UM_IOMAP3 = (FM1_UM_IOMAP3 & ~0x00F00000u) | 0x00100000u; /* TX select = 1 */
    FM1_PR(FM1_PC, FM1_DIR) &= ~(1u << 7);                /* PC7 output */
    FM1_PR(FM1_PC, FM1_DIE) |= 1u << 7;
    FM1_PR(FM1_PC, FM1_PU) &= ~(1u << 7);
    FM1_PR(FM1_PC, FM1_PD) &= ~(1u << 7);
    FM1_PR(FM1_PC, FM1_HD) |= 1u << 7;
    FM1_UT1_CON0 = 0x3400u;
    FM1_UT1_BAUD = 383u;                                  /* 48 MHz / 31250 / 4 - 1 */
    __asm__ volatile("csync" ::: "memory");
    FM1_UT1_CON0 |= 0x24u;                                /* TX DMA, as the stock init does */
    __asm__ volatile("csync" ::: "memory");
    FM1_UT1_CON0 |= 1u;
}

static void fm1_uart1_tx_midi(uint32_t pkt)
{
    uint8_t cin = (uint8_t)(pkt & 15u);
    uint8_t n, i, b[3];
    if (cin < 8u || cin > 0xEu)
        return;
    b[0] = (uint8_t)(pkt >> 8);
    b[1] = (uint8_t)(pkt >> 16);
    b[2] = (uint8_t)(pkt >> 24);
    n = (cin == 0xCu || cin == 0xDu) ? 2u : 3u;
    for (i = 0; i < n; i++) {
        if (fm1_tx_w - fm1_tx_r >= 64u)
            return;
        fm1_txq[fm1_tx_w & 63u] = b[i];
        fm1_tx_w++;
    }
}

static void fm1_uart1_tx_pump(void)
{
    uint32_t n = 0;
    if ((int32_t)(fm1_ticks() - fm1_tx_until) < 0)
        return;
    while (fm1_tx_r != fm1_tx_w && n < 8u) {
        fm1_txbuf[n++] = fm1_txq[fm1_tx_r & 63u];
        fm1_tx_r++;
    }
    if (!n)
        return;
    FM1_UT1_TXADR = (uint32_t)(uintptr_t)fm1_txbuf;
    __asm__ volatile("csync" ::: "memory");
    FM1_UT1_TXCNT = (uint16_t)n;
    fm1_tx_until = fm1_ticks() + n * 8640u;               /* 360 us, 10 bits at 31250 baud */
}
#endif
