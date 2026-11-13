/* shim: the network block is not part of what this test checks */
#include <stdint.h>
#define NB_SAVE_NES 5
static inline void netblk_saved(uint8_t kind, uint8_t slot, const char *path) {
  (void)kind; (void)slot; (void)path;
}
