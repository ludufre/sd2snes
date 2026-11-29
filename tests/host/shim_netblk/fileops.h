/* Host shim for src/fileops.h (run_netblk.sh): the open netblk_room_game makes */
#ifndef HOST_NB_FILEOPS_H
#define HOST_NB_FILEOPS_H
#include <stdint.h>
typedef int FRESULT;
typedef uint8_t BYTE;
#define FA_READ 0x01
extern FRESULT file_res;
void file_open(const uint8_t *filename, BYTE flags);
void file_close(void);
#endif
