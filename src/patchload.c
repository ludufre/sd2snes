/* The patch of a game load. */
#include <string.h>
#include "config.h"
#include "uart.h"
#include "smc.h"
#include "memory.h"
#include "fpga_spi.h"
#include "loadctx.h"
#include "patch.h"
#include "patch_copier.h"
#include "timer.h"

extern uint8_t ips_recore_active;   /* memory.c: this is the recore reload of a patched load */

/* Apply the patch this load requested to the image already staged in PSRAM, with the
   SNES held in reset.

   The two bases below differ on purpose: the patcher writes at SRAM_ROM_ADDR +
   load_address, the recore fingerprint reads base_addr + load_address.  They agree for
   every real load; do not unify them. */
uint8_t load_apply_patch(const load_ctx_t *c) {
  DWORD filesize = c->filesize;
  uint8_t patch_ok;
  /* On a recore reload, fpga_pgm() (load_reconfigure_fpga) wiped all of SDRAM, including the
     patch list that ips_find_patches() staged once before LOADROM.  The
     patch's full path survives in MCU RAM as current_ips_srm_source, so
     re-stage it into SDRAM at the same slot patch_apply() reads, otherwise
     the re-patch would open an empty path and silently leave the ROM
     unpatched.  The scan scratch behind patch_basename_at() is gone for good
     though, so drop the scan: a CMD_PATCH_META_SAVE arriving afterwards must
     not pair this ROM's flags with another ROM's basenames. */
  if(ips_recore_active && current_ips_srm_source[0]) {
    ips_scan_count = 0;
    sram_writeblock(current_ips_srm_source,
                    SRAM_IPS_TEXT_ADDR + IPS_PATH_BASE
                      + (uint32_t)(ips_pending_index - 1) * IPS_PATH_LEN,
                    (uint16_t)(strlen((char*)current_ips_srm_source) + 1));
    /* The header-mode override sits in the same wiped region; restage it too
       or the re-patch silently falls back to auto-detect. */
    sram_writebyte(current_ips_flags,
                   SRAM_IPS_LIST_ADDR + IPS_FLAGS_BASE
                     + (uint32_t)(ips_pending_index - 1));
  }

  /* The chip-converting-BPS recore decision is taken right after the stream (see the
     single-pass recore block in load_rom); the post-patch smc re-detect below is the
     safety net for a probe miss. */

  /* Dispatch to ips_apply or bps_apply based on the patch file extension.
     For IPS: pass the copier-header size so offset correction works when
     the IPS was authored for a headered ROM.  For combo ROMs
     romprops.offset carries a slot shift in the upper bits; mask those
     off to get just the header size (0 or 0x200).
     BPS encodes exact sizes so no header correction is needed there. */
  uint32_t ips_header_size = romprops.offset & 0xFFFFF;
  /* IPS-only auto-detection (folded into ips_apply's pass-1, so the IPS is
     scanned only once): an IPS authored for a headered ROM but applied to a
     headerless base (offset 0) lands 512 bytes too high.  ips_apply validates
     the SNES internal header of each hypothesis and shifts by 512 only when
     the headered image coheres and the literal one does not (conservative).
     romprops.header_address (0x7FB0 LoROM / 0xFFB0 HiROM) locates the header;
     BPS ignores it.  The user can pin the convention per patch on the patch
     screen; that override is staged in the patch's flags byte and read by
     ips_apply itself.  ips_header_adj_used reports which rule won ->
     breadcrumb $FF072E below (D0 literal / D1 auto / D2 forced headered /
     D3 forced headerless). */
  ips_header_adj_used = 0;
  /* Approach B: drive the FPGA copier from the MCU (the SNES is held in reset
     here) for a BPS when the currently-loaded core carries the copier (probe).
     IPS or a core without the copier fall through to the byte-by-byte apply.  A copier op failure returns 0 and is
     treated as a patch error (the probe makes a runtime failure unlikely). */
  uint32_t ips_end;
  uint8_t  copier_avail = patch_copier_available();
  if(copier_avail) {
    extern uint32_t patch_targetread_bytes;
    printf("BPS copier path (MCU-driven, SNES in reset)\n");
    tick_t t_copier = getticks();
    ips_end = patch_apply_copier(SRAM_IPS_LIST_ADDR, ips_pending_index,
                                 SRAM_ROM_ADDR + romprops.load_address,
                                 romprops.romsize_bytes, ips_header_size,
                                 romprops.header_address);
    uint32_t patch_ms = (uint32_t)(getticks() - t_copier) * 10u; /* 1 tick = 10ms */
    /* DEBUG ($FF0724 marker, $FF0721 op count): B1 = copier applied OK,
       B2 = copier failed mid-apply (timeout). */
    sram_writebyte(ips_end ? 0xB1 : 0xB2, 0xFF0724L);
    uint32_t n = patch_copier_count();
    sram_writebyte((uint8_t)(n),       0xFF0721L);
    sram_writebyte((uint8_t)(n >> 8),  0xFF0722L);
    sram_writebyte((uint8_t)(n >> 16), 0xFF0723L);
    /* DEBUG breakdown: $FF0728 = patch time ms (16b), $FF072A = TargetRead
       byte-by-byte volume (24b) -> copier-op overhead vs literal volume. */
    sram_writebyte((uint8_t)(patch_ms),       0xFF0728L);
    sram_writebyte((uint8_t)(patch_ms >> 8),  0xFF0729L);
    sram_writebyte((uint8_t)(patch_targetread_bytes),       0xFF072AL);
    sram_writebyte((uint8_t)(patch_targetread_bytes >> 8),  0xFF072BL);
    sram_writebyte((uint8_t)(patch_targetread_bytes >> 16), 0xFF072CL);
  } else {
    ips_end = patch_apply(SRAM_IPS_LIST_ADDR, ips_pending_index,
                          SRAM_ROM_ADDR + romprops.load_address,
                          romprops.romsize_bytes, ips_header_size,
                          romprops.header_address);
    /* B3 = copier not in this core (probe failed) or an IPS. */
    sram_writebyte(0xB3, 0xFF0724L);
  }
  ips_pending_index = 0;
  if(bps_status == BPS_ST_DIRTY && !rom_export_active) {
    load_ctx_t again = *c;
    again.flags &= ~LOADROM_WAIT_SNES;
    load_stream(&again);
    if(!load_stream_res) bps_status = BPS_ST_RESTAGED;
  }
  sram_writebyte(bps_status, 0xFF0725L);
  /* IPS header-convention breadcrumb (set by ips_apply; D0 for BPS):
     D0 literal, D1 auto-detected +512, D2 user forced headered,
     D3 user forced headerless. */
  sram_writebyte(0xD0 + ips_header_adj_used, 0xFF072EL);
  patch_ok = (ips_end > 0); /* 0 => patch error / FPGA stall */
  patch_last_ok = patch_ok;
  /* Exact byte length of the patched image, for CMD_EXPORT_PATCHED_ROM.
     Deliberately NOT romprops.romsize_bytes: the doubling loop in load_setup_masks ("while
     filesize > romsize_bytes + offset") has already rounded that UP to a
     power of two, because it drives the FPGA ROM mask.  A 3 MB ROM therefore
     reports 4 MB, and exporting that would append a megabyte of zero padding
     -- producing a file whose CRC matches nothing Floating IPS or
     RomPatcher.js generates, which is the whole point of the export.
     The true headerless payload is filesize minus the copier header, the same
     expression sram_crc_romsize uses below.  A BPS states its target size
     outright; an IPS only reports the highest offset it wrote, which for a
     small hack is far short of the ROM, so there the original length is the
     floor.  Combo ROMs keep the old value: their offset carries a slot shift
     and filesize spans every slot, so the subtraction would not mean this.
     DEPENDS ON THE EXPORT REFUSING .gb: the SGB path reassigns filesize to the
     size of the .gb while romprops still describes the SGB BIOS, so the
     subtraction would not mean this there.  patch_export_command gates on
     path_is_gb(), the same predicate that gates sgb_id() -- keep them together. */
  uint32_t rom_bytes = romprops.romsize_bytes;
  if(!romprops.has_combo && filesize > ips_header_size)
    rom_bytes = filesize - ips_header_size;
  if((current_ips_flags & PATCH_FLAG_TYPE_MASK) == PATCH_TYPE_BPS)
    patch_export_size = ips_end;
  else
    patch_export_size = (ips_end > rom_bytes) ? ips_end : rom_bytes;
  /* If the IPS patch wrote past the original ROM boundary (ROM expansion
     hack), expand the FPGA ROM mask so those new banks are accessible.
     romprops.romsize_bytes is always a power of 2, so a simple left-
     shift loop finds the next fitting power of 2. */
  if(ips_end > romprops.romsize_bytes) {
    /* IPS/BPS patches authored for a headered (512-byte copier prefix)
       ROM image sometimes have max_end that overshoots a clean power-of-2
       ROM boundary by exactly 512 bytes.  Those extra bytes are the
       copier header padding, not real ROM data, so they must not cause
       the mask to double.  Snap ips_end back to the clean boundary when
       the overshoot is ≤ 512 bytes. */
    if (ips_end > 512) {
      /* Largest power-of-2 that is ≤ ips_end */
      uint32_t p2 = ips_end;
      p2 |= p2 >> 1; p2 |= p2 >> 2; p2 |= p2 >> 4;
      p2 |= p2 >> 8; p2 |= p2 >> 16;
      p2 = (p2 + 1) >> 1;
      if (p2 < ips_end && ips_end - p2 <= 512) {
        printf("IPS/BPS: header padding trimmed 0x%lx -> 0x%lx\n",
               (unsigned long)ips_end, (unsigned long)p2);
        ips_end = p2;
      }
    }
    uint32_t new_size = romprops.romsize_bytes;
    while(new_size < ips_end) new_size <<= 1;
    /* For LoROM (mapper_id 1) the FPGA address formula uses ~A23 to
       overlay the two SNES bank halves onto the same SRAM window.
       This only works correctly when the ROM mask has bit 22 clear
       (i.e. mask <= 0x3FFFFF, ROM <= 4 MB).  LoROM's addressing limit
       is 4 MB regardless of IPS expansion, so if the loop doubled past
       4 MB (typically due to a single stray IPS byte sitting just past
       the 4 MB boundary), cap new_size back to 4 MB. */
    if(romprops.mapper_id == 1 && new_size > 0x400000)
      new_size = 0x400000;
    printf("IPS ROM expansion: %lx -> %lx (mask %lx)\n",
           romprops.romsize_bytes, new_size, new_size - 1);
    romprops.romsize_bytes = new_size;
    set_rom_mask(new_size - 1);
  }
  return patch_ok;
}
