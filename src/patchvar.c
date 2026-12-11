/* The global variables of patch.c, when patch.c is built into a card overlay. */
#include "config.h"
#include "patch.h"

uint8_t ips_pending_index;
uint8_t patch_order[IPS_MAX_PATCHES] __attribute__((section(".ahbram")));
uint8_t ips_scan_count;
uint8_t ips_header_adj_used;
uint32_t patch_targetread_bytes;   /* DEBUG: bytes written byte-by-byte by TargetRead */
