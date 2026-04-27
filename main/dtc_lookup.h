#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Returnează descrierea în română a unui cod DTC, sau nullptr dacă nu e în dicționar.
// code: valoare 16-bit encodată OBD2 (ex. P0335 = 0x0335)
const char *dtc_lookup(uint16_t code);

// Decodează 2 octeți din răspunsul OBD2 Mode 03 în cod DTC 16-bit.
uint16_t    dtc_decode(uint8_t byte_a, uint8_t byte_b);

// Formatează codul DTC ca string ASCII (ex. 0x0335 → "P0335"). buf >= 8 octeți.
void        dtc_to_str(uint16_t code, char *buf);

#ifdef __cplusplus
}
#endif
