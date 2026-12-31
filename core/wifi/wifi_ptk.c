/* SPDX-License-Identifier: GPL-3.0-only OR MPL-2.0 */
/* Copyright (C) 2026 Henri David; PTK routine only, from SUM-1 wifi_sta.c. */
#include "wifi_sta.h"
#include <string.h>
void wifi_sta_derive_ptk(const uint8_t pmk[32], const uint8_t spa[6], const uint8_t aa[6],
                         const uint8_t snonce[32], const uint8_t anonce[32], uint8_t ptk[48])
{
    uint8_t data[76];
    const uint8_t *min_mac, *max_mac;
    const uint8_t *min_nonce, *max_nonce;

    if (memcmp(spa, aa, 6) < 0) {
        min_mac = spa;
        max_mac = aa;
    } else {
        min_mac = aa;
        max_mac = spa;
    }

    if (memcmp(snonce, anonce, 32) < 0) {
        min_nonce = snonce;
        max_nonce = anonce;
    } else {
        min_nonce = anonce;
        max_nonce = snonce;
    }

    memcpy(data, min_mac, 6);
    memcpy(data + 6, max_mac, 6);
    memcpy(data + 12, min_nonce, 32);
    memcpy(data + 44, max_nonce, 32);

    wc_prf(pmk, 32, "Pairwise key expansion", data, 76, ptk, 48);
}
