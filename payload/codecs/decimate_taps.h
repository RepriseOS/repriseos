/* SPDX-License-Identifier: GPL-3.0-only */
/* Generated half-band low-pass filters (Kaiser-windowed sinc, beta 8.5) for
 * halving the sample rate; see convert.c. Only the odd-offset taps are
 * nonzero: tap[j] (Q24) applies to x[c - 1 - 2j] + x[c + 1 + 2j], and the
 * centre tap is 1/2.
 *   96k->48k and 88.2k->44.1k: aliasing into 0-20 kHz below -85 dB, flat to 20 kHz.
 *   192k->48k, 176.4k->44.1k (both stages): below -85 dB. */

#define HALFBAND_LENGTH 119
static const int32_t halfband_taps[30] = {
    5334249, -1761836, 1037840, -721093, 540468, -422109, 337669, -273961,
    224027, -183851, 150948, -123688, 100950, -81926, 66007, -52719,
    41678, -32562, 25099, -19049, 14203, -10375, 7398, -5127,
    3431, -2197, 1328, -738, 359, -132,
};

#define HALFBAND_WIDE_LENGTH 27
static const int32_t halfband_wide_taps[7] = {
    5215665, -1435378, 578956, -218873, 65980, -12756, 601,
};
