/**
 * \file crc32.h
 * Functions and types for CRC checks.
 *
 * Generated on Sat Sep 25 18:06:37 2010,
 * by pycrc v0.7.1, http://www.tty1.net/pycrc/
 * using the configuration:
 *    Width        = 32
 *    Poly         = 0x04c11db7
 *    XorIn        = 0xffffffff
 *    ReflectIn    = True
 *    XorOut       = 0xffffffff
 *    ReflectOut   = True
 *    Algorithm    = table-driven
 *    Direct       = True
 *****************************************************************************/
#ifndef __CRC___H__
#define __CRC___H__

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * The definition of the used algorithm.
 *****************************************************************************/
#define CRC_ALGO_TABLE_DRIVEN 1

/**
 * Calculate the initial crc value.
 *
 * \return     The initial crc value.
 *****************************************************************************/
static inline uint32_t crc32_init(void)
{
  return 0xffffffff;
}

/**
 * Update the crc value with new data.
 *
 * \param crc      The current crc value.
 * \param data     Pointer to a buffer of \a data_len bytes.
 * \param data_len Number of bytes in the \a data buffer.
 * \return         The updated crc value.
 *****************************************************************************/
uint32_t crc32_update(uint32_t crc, const unsigned char data);

/* the same update, inlined: for the per-byte PSRAM loops (calc_sram_crc*), where the call
   was a measurable part of the cost per byte */
extern const uint32_t crc32_table[16];
static inline __attribute__((always_inline)) uint32_t crc32_update_inline(uint32_t crc, uint8_t data)
{
  crc = crc32_table[(crc ^ data) & 0x0f] ^ (crc >> 4);
  crc = crc32_table[(crc ^ (data >> 4)) & 0x0f] ^ (crc >> 4);
  return crc;
}

/**
 * Calculate the final crc value.
 *
 * \param crc  The current crc value.
 * \return     The final crc value.
 *****************************************************************************/
static inline uint32_t crc32_finalize(uint32_t crc)
{
  return crc ^ 0xffffffff;
}


#ifdef __cplusplus
}           /* closing brace for extern "C" */
#endif

#endif      /* __CRC___H__ */
