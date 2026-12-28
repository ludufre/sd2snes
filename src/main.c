#include <string.h>
#include "config.h"
#include "version.h"
#include "clock.h"
#include "uart.h"
#include "bits.h"
#include "power.h"
#include "timer.h"
#include "ff.h"
#include "diskio.h"
#include "spi.h"
#include "fileops.h"
#include "fpga.h"
#include "fpga_spi.h"
#include "filetypes.h"
#include "memory.h"
#include "snes.h"
#include "bsx_dl.h"
#include "radio.h"
#include "led.h"
#include "sort.h"
#include "cic.h"
#include "tests.h"
#include "cli.h"
#include "sdnative.h"
#include "crc.h"
#include "smc.h"
#include "snesamp.h"
#include "msu1.h"
#include "xc.h"
#include "rtc.h"
#include "sysinfo.h"
#include "cfg.h"
#include "savestate.h"
#include "theme.h"
#include "manual.h"
#include "nes.h"
#include "menucmd.h"
#include "menuovl.h"
#include "module.h"
#include "cheat.h"
#include "wdiag.h"

//usb
#include "usb.h"
#include "usbhw.h"
#include "cdcuser.h"
#include "usbinterface.h"
#include "fileman.h"
#include "ovl.h"
#include "netblk.h"
#include "memtest.h"
#include "bgaudio.h"
_Static_assert(OVL_ERR_MISSING == MENU_ERR_SUPPLFILE && OVL_ERR_REFUSED == MENU_ERR_OVL,
               "ovl_err is published as the menu's popup code");
_Static_assert(sizeof("/sd2snes/ovl1.im3") - 9 == SRAM_OVL_NAME_LEN, "the overlay's file name fills OVL_NAME");

int sd_offload = 0, ff_sd_offload = 0, sd_offload_tgt = 0;
int sd_offload_partial = 0;
int sd_offload_start_mid = 0;
int sd_offload_end_mid = 0;
uint16_t sd_offload_partial_start = 0;
uint16_t sd_offload_partial_end = 0;

uint16_t current_features = 0;

int snes_boot_configured, firstboot;
extern const uint8_t *fpga_config;

volatile enum diskstates disk_state;
extern volatile tick_t ticks;
extern snes_romprops_t romprops;
extern volatile int reset_changed;

extern volatile cfg_t CFG;
extern volatile mcu_status_t STM;
extern volatile snes_status_t STS;

/* Firmware-header placeholder: never referenced by code (filled post-build via
   objcopy --update-section .fwhdr). The linker KEEP()s it, but under -flto the
   whole-program optimizer would drop the unreferenced symbol BEFORE the linker
   sees it, so `used` is required to make LTO keep .fwhdr alive. */
const char fwhdr[CONFIG_FW_HEADERSIZE] __attribute__ ((used, section(".fwhdr")));

void menu_cmd_readdir(void) {
  uint8_t path[256];
  SNES_FTYPE filetypes[16];
  snes_get_filepath(path, 256);
  snescmd_readstrn(filetypes, SNESCMD_MCU_PARAM + 8, sizeof(filetypes));
  uint32_t tgt_addr = snescmd_readlong(SNESCMD_MCU_PARAM + 4) & 0xffffff;
printf("path=%s tgt=%06lx types=", path, tgt_addr);
uart_puts_hex((char*)filetypes);
uart_putc('\n');
  uint16_t msu_rom;
  uint16_t n = scan_dir(path, tgt_addr, filetypes, &msu_rom);
  /* Historical note: the file-STRING table used to grow through $C3..$C7 -- straight through
     BOTH manual staging regions -- which is why every READDIR invalidates the "page already
     resident" memo (a stale memo made the viewer DMA filenames into VRAM as tiles). The dir
     buffer moved to $DB/$DC-$DF with the 3-bank menu, so the overlap is gone, but the
     invalidation stays: it is cheap and the menu-side viewer exit still fires this READDIR
     to rebuild the listing (see snes/manhost.a65). */
  manual_invalidate_resident();
  /* Hand the authoritative entry count back to the menu through the snescmd
     param region (BRAM-backed, reliable to read from the SNES immediately).
     The menu sets dirend_addr = n*4 from this instead of scanning the SDRAM dir
     table at SRAM_DIR_ADDR itself, which can read a stale/partial buffer in the short
     window right after this write -> bogus short dirend -> broken pagination. */
  snescmd_writeshort(n, SNESCMD_MCU_PARAM);
  /* A folder that opens as its MSU-1 ROM: +4..5 = that ROM's index in the sorted table and
     +7 = 'M'. The menu zeroes +7 before sending the command, so a firmware without this leaves
     the answer at "no". +4..6 (the target address) were consumed before the scan. */
  if(msu_rom != DIR_NO_MSU_ROM) {
    snescmd_writeshort(msu_rom, SNESCMD_MCU_PARAM + 4);
    snescmd_writebyte('M', SNESCMD_MCU_PARAM + 7);
  }
}

#ifdef GBC_WEDGE_DIAG
/* in-game loop condition of the wedge diagnostic build: same fpga_test(), plus
   the heartbeat and a count of bad test tokens (wdiag.h) */
static uint8_t wd_loop_test(void) {
  WD_SITE(WD_SITE_LOOP_TEST);
  uint8_t t = fpga_test();
  if(t != FPGA_TEST_TOKEN) wd_fpga_test_bad(t);
  wd_heartbeat();
  return t;
}
#define LOOP_FPGA_TEST() wd_loop_test()
#else
#define LOOP_FPGA_TEST() fpga_test()
#endif

/* 1 = the last menu load booted the tour: the menu effects are in SRAM_ONB_SFX_ADDR (memmap.h) */
static uint8_t sfx_in_tour;

int main(void) {
  power_init();
#ifdef GBC_WEDGE_DIAG
  wd_init();
#endif
  GPIO_MODE_OUT(SNES_CIC_PAIR_REG, SNES_CIC_PAIR_BIT);
  SET_BIT(SNES_CIC_PAIR_REG, SNES_CIC_PAIR_BIT);
  GPIO_MODE_OUT(FPGA_SSREG, FPGA_SSBIT);

#ifdef DAC_DEMREG
  BITBAND(DAC_DEMREG->FIODIR, DAC_DEMBIT) = 1;
  BITBAND(DAC_DEMREG->FIOSET, DAC_DEMBIT) = 1;
#endif
  /* pull-down CIC data lines */
  GPIO_PULLDOWN(SNES_CIC_D0_REG, SNES_CIC_D0_BIT);
  GPIO_PULLDOWN(SNES_CIC_D1_REG, SNES_CIC_D1_BIT);

  /* pull-up SuperCIC status line so missing CIC clock doesn't result in lockup */
  GPIO_PULLUP(SNES_CIC_STATUS_REG, SNES_CIC_STATUS_BIT);

 /* PCLKSEL settings applied by above peripheral inits may be ineffective after
    PLL0 has been connected, so first disconnect PLL0, then do peripheral setup
    Erratum ES_LPC175x - PCLKSELx.1 */
  clock_disconnect();
  snes_init();
  snes_reset(1);
  timer_init();
  uart_init();
  fpga_spi_init();
  spi_preinit();
  led_init();
  led_std();
 /* and setup & connect PLL0 again */
  clock_init();

  led_std();
  sdn_init();

 /* USB initialization. Not affected by PCLKSELx.1 erratum */
  USB_Init ();
  CDC_Init (0x00);
  USB_Connect (1);

  printf("\n\n" DEVICE_NAME "\n===============\nfw ver.: " CONFIG_VERSION "\ncpu clock: %d Hz\n", CONFIG_CPU_FREQUENCY);
#ifdef CONFIG_MK3_STM32
  printf("AHB1ENR=%lx\n", RCC->AHB1ENR);
  printf("AHB2ENR=%lx\n", RCC->AHB2ENR);
  printf("APB1ENR=%lx\n", RCC->APB1ENR);
  printf("APB2ENR=%lx\n", RCC->APB2ENR);
#else
  printf("PCONP=%lx\n", LPC_SC->PCONP);
#endif
  file_init();

  cic_preinit();
  cic_init(0);

  fpga_init();
  firstboot = 1;
  while(1) {
    snes_boot_configured = 0;
    while(get_cic_state() == CIC_FAIL) {
      rdyled(0);
      readled(0);
      writeled(0);
      delay_ms(500);
      rdyled(1);
      readled(1);
      writeled(1);
      delay_ms(500);
    }
    /* some sanity checks */
    uint8_t card_go = 0;
    while(!card_go) {
      if(disk_status(0) & (STA_NODISK)) {
        snes_bootclear();
        delay_ms(50);
        snes_bootprint_version();
        snes_bootprint_center( 8, "No SD Card found!");
        snes_bootprint_center( 9, "\x12\x13\x13\x13\x13\x13\x13\x13\x13\x13\x13\x13\x13\x13\x13\x13\x13\x13\x13\x11");
        snes_bootprint_center(11, "Please insert SD Card and");
        snes_bootprint_center(13, "make sure it is seated");
        snes_bootprint_center(15, "properly.");
        cli_entrycheck();
        while(disk_status(0) & (STA_NODISK));
        snes_bootprint_center(17, "SD Card inserted!");
        delay_ms(200);
      }
      file_open((uint8_t*)MENU_FILENAME, FA_READ);
      if(file_status != FILE_OK) {
        char *errorname;
        errorname = get_fresult_friendlyname(file_res);
        snes_bootclear();
        delay_ms(50);
        snes_bootprint_version();
        snes_bootprint_center( 5, "Could not load menu ROM!");
        snes_bootprint_center( 6, "\x12\x13\x13\x13\x13\x13\x13\x13\x13\x13\x13\x13\x13\x13\x13\x13\x13\x13\x13\x13\x13\x13\x13\x13\x13\x11");
        snes_bootprint_center( 9, "Error: %s", errorname);
        snes_bootprint_center(12, "Check that your card is wor-");
        snes_bootprint_center(14, "king, formatted correctly");
        snes_bootprint_center(16, "(MBR+FAT32), and that the");
        snes_bootprint_center(18, "file " MENU_FILENAME);
        snes_bootprint_center(20, "exists.");
        cli_entrycheck();
        while((disk_status(0) & ~STA_PROTECT) == 0);
      } else {
        card_go = 1;
      }
      file_close();
    }
    if(fpga_config == FPGA_ROM) {
      snes_bootclear();
      snes_bootprint_version();
      snes_bootprint_center(12, "Loading ...");
    }
    led_pwm();
    rdyled(1);
    readled(0);
    writeled(0);

    cic_init(0);

    if(firstboot) {
      cfg_load();
      cfg_save();
      cfg_validity_check_listed_games(LAST_FILE);
      cfg_validity_check_listed_games(FAVORITES_FILE);
    }
    if(fpga_config != FPGA_BASE) fpga_pgm((uint8_t*)FPGA_BASE);
    if(firstboot) netblk_init();   /* PSRAM keeps old contents: never trust them */
    if(firstboot) theme_pv_init();
    STM.num_recent_games = cfg_dump_listed_games_for_snes(LAST_FILE, SRAM_LASTGAME_ADDR, 1);
    STM.num_favorite_games = cfg_dump_listed_games_for_snes(FAVORITES_FILE, SRAM_FAVORITEGAMES_ADDR, 0);
#ifdef CONFIG_MK2
    STM.is_mk2 = 1;   /* board identity; the menu greys the Game Boy Color rows with it, see snes.h */
#else
    STM.is_mk2 = 0;
#endif
    menucmd_export_boot_nav(firstboot);
    led_set_brightness(CFG.led_brightness);

    /* DEBUG: boot-time self-test of the MCU-driven copier in fpga_base (SNES in
       reset here).  Writes 0x01 to $FF0726 if the copier works, 0x00 if not, for a
       USB read -- proves the FPGA change independent of any patch / chip core. */
    { extern int patch_copier_available(void);
      sram_writebyte(patch_copier_available() ? 0x01 : 0x00, 0xFF0726L); }

    /* load menu */
    hwtest_watch_begin();
    sram_writelong(0x12345678, SRAM_SCRATCHPAD);
    fpga_dspx_reset(1);
    uart_putc('(');
    /* The first-boot tour boots through this same menu load: it needs the menu's
       mapper and command window, not a game's.  A load failure falls back to the
       menu. */
    /* The tour's image reaches over the menu effects' window ($CC-$CF): a load that tried
       it, and the first menu load after it, move the window (msu1.c menu_sfx_window) --
       to SRAM_ONB_SFX_ADDR while the tour runs, back to SRAM_MENU_SFX_ADDR after it. */
    uint8_t sfx_move = onboarding_pending | sfx_in_tour;
    if(!onboarding_pending || !load_rom((uint8_t*)ONBOARDING_FILENAME, SRAM_MENU_ADDR, 0)
       || load_stream_res) {
      onboarding_pending = 0;
      /* The menu image, whole or not at all: a load that could not open the file or stopped
         short of its end (load_stream_res) is done again, never booted -- the banks it did
         not reach would still hold the image before it.  Meanwhile the console stays in
         reset and a USB host is served: it can put the file back. */
      while(!load_rom((uint8_t*)MENU_FILENAME, SRAM_MENU_ADDR, 0) || load_stream_res) {
        printf("menu load failed\n");
        snes_reset(1);
        menu_handoff = 0;
        for(int i = 0; i < 50; i++) {
          usbint_handler();
          cli_entrycheck();
          sleep_ms(10);
        }
      }
    }
    if(firstboot) {
      uint8_t hwt = hwtest_armed_start();
      if(hwt == HWTEST_REFUSED) continue;
      if(hwt == HWTEST_STARTED) {
        firstboot = 0;
        goto game_start;
      }
    }
    if(sfx_move) {
      sfx_in_tour = onboarding_pending;
      menu_sfx_window(sfx_in_tour ? SRAM_ONB_SFX_ADDR : SRAM_MENU_SFX_ADDR);
    }
    /* card overlays: an image still in RAM must not vouch for a file that is gone or
       replaced, and a file refused before may have been fixed: re-read both from the
       card on every menu load (theme_apply below is the first ovl1 user) */
    ovl_recheck();
    /* apply the selected menu theme (if any) by patching the gfxptr regions of
       the just-loaded image in PSRAM, before the SNES runs setup_gfx.  The tour
       carries a _GFXPTR_ table too (logo, gradient, selection bar), so it looks
       like the user's menu.  Fail-safe: a missing/bad theme leaves the baked
       image untouched. */
    theme_apply();
    /* a .sfn picked in the browser replaces the image's font (menu and tour alike) */
    theme_font_file();
    /* font edge remaps (outline ring / anti-alias step): the theme's own flags
       OR'd with the CFG.text_outline / CFG.text_antialias options, so the user
       toggles apply with or without a theme. Must run after theme_apply, which
       publishes the flags of the theme it just applied. */
    theme_font_edges();
    /* card overlay check, once per menu load: the menu shows a popup when an ovl*.* file is
       missing or refused (corrupt, or from another firmware build -- an update of the
       firmware file alone), instead of the theme, covers, System Information, patches and
       saves just going quiet.  ovl1 is in the block already (theme_apply above, after
       ovl_recheck), and the others are checked by their header (magic, build, size) without
       loading them, so the block keeps ovl1 for the browser's first cover; a body that is
       corrupt under a good header is refused at its first use, without the popup.  Only the
       first bad file is named. */
    {
      uint8_t id = ovl_check();
      /* config.yml not read at power-on (the session runs on the defaults): say so even when
         ovl6's header passes the check above */
      if(!id && cfg_load_err) { id = 6; ovl_err = cfg_load_err; }
      sram_writebyte(id ? ovl_err : 0, SRAM_OVL_STATUS_ADDR);
      if(id) sram_writeblock((void *)(ovl_file(id) + 9), SRAM_OVL_NAME_ADDR, SRAM_OVL_NAME_LEN);
    }
    /* force memory size + mapper */
    set_rom_mask(0x3fffff);
    set_mapper(0x7);
    /* disable all cheats+hooks */
    fpga_write_cheat(7, 0x3f00);
    /* reset DAC */
    dac_pause();
    dac_reset(0);
    uart_putc(')');
    uart_putcrlf();

    sram_writebyte(0, SRAM_CMD_ADDR);
    /* menu sound effects: start with an empty SFX mailbox (dedicated byte,
       outside the command handshake - see snes.c menu_main_loop) */
    snescmd_writebyte(0, SNESCMD_SFX_MAILBOX);

    if((rtc_state = rtc_isvalid()) != RTC_OK) {
      printf("RTC invalid!\n");
      STM.rtc_valid = 0xff;
      set_bcdtime(0x20120701000000LL);
      set_fpga_time(0x20120701000000LL);
      invalidate_rtc();
    } else {
      printf("RTC valid!\n");
      STM.rtc_valid = 0;
      set_fpga_time(get_bcdtime());
    }
    sram_memset(SRAM_SYSINFO_ADDR, 13*40, 0x20);
    printf("SNES GO!\n");
    /* The onboarding tour can hand the console over without a reset: it waits in WRAM
       and jumps into the menu once MCU_CMD_RDY shows up, with the S-SMP still playing.
       The byte tells the menu's coldboot to leave the APU alone. */
    snescmd_writebyte(menu_handoff ? MENU_HANDOFF_MAGIC : 0, SNESCMD_MENU_HANDOFF);
    /* The card is read here, with the console still held: once it is released the menu
       waits for this loop's ready, and every card access in between lengthens that wait. */
    STM.autoboot_enabled = cfg_is_autoboot_enabled();
    /* The power-on screen: only on the first menu load since power-on, and not when
       autoboot is about to start a game. */
    snescmd_writebyte((firstboot && CFG.boot_intro && !STM.autoboot_enabled)
                      ? BOOT_INTRO_MAGIC : 0, SNESCMD_BOOT_INTRO);
    /* ...and the intro on the card after it (or alone): the menu's coldboot streams it
       (SNES_CMD_INTRO_MSU, msu1_intro) */
    snescmd_writebyte((firstboot && !cfg_is_autoboot_enabled() && f_stat((const TCHAR*)INTRO_MSU_FILENAME, NULL) == FR_OK)
                      ? BOOT_CLIP_MAGIC : 0, SNESCMD_BOOT_CLIP);
    snescmd_writebyte((firstboot && f_stat((const TCHAR*)HWTEST_ROM, NULL) == FR_OK)
                      ? HWTEST_PAD_MAGIC : 0, SNESCMD_HWTEST_PAD);
    /* The menu publishes port 1's controller ID here every frame; an older menu never
       writes it, so it must not outlive the menu that wrote it. */
    sram_writebyte(0, SRAM_PAD1_ID_ADDR);
    bgaudio_publish();
    if(!menu_handoff) snes_reset(1);
    fpga_reset_srtc_state();
    if(!firstboot) {
      if(STS.is_u16 && (STS.u16_cfg & 0x01)) {
        delay_ms(59*SNES_RESET_PULSELEN_MS);
      }
    }
    firstboot = 0;
    delay_ms(SNES_RESET_PULSELEN_MS);
    sram_writebyte(32, SRAM_CMD_ADDR);

    fpga_set_dac_boost(CFG.msu_volume_boost);
    theme_pv_swap();
    cfg_load_to_menu();
    cfg_save();
    theme_pv_swap();
    if(!menu_handoff) snes_reset(0);
    menu_handoff = 0;

/* Since the Super Nt workaround requires pair mode to be disabled during reset
   (or the Super Nt doesn't boot), pair mode can only be enabled after reset,
   so we need to get the CIC state later to actually detect pair mode.
   A delay is required so the CICs can settle before getting the state. */
    delay_ms(100);
    enum cicstates cic_state = get_cic_state();
    switch(cic_state) {
      case CIC_PAIR:
        STM.pairmode = 1;
        printf("PAIR MODE ENGAGED!\n");
        cic_pair(CFG.vidmode_menu, CFG.vidmode_menu);
        break;
      case CIC_SCIC:
        STM.pairmode = 1;
        break;
      default:
        STM.pairmode = 0;
    }
    status_load_to_menu();
    fileman_publish();             /* the clipboard icon: what survived in this firmware's RAM */
    STM.reset_to_menu_active = 0;  /* SRAM now holds the flag for the SNES; zero in RAM so later status_load_to_menu() calls don't re-broadcast it */
    STM.restore_browser = 0;       /* same one-shot contract: this boot consumes it (see browser_pos_save) */
    /* the memory test wrote over the whole PSRAM (memtest_forget): NETBLK and the Link's area as
       at power-on.  Here and not next to the first boot's: the menu load above is what ends an
       internet radio session (load_rom), and netblk_init would hide one from it */
    if(memtest_reinit) {
      memtest_reinit = 0;
      netblk_init();
    }
    netblk_menu();
    /* a refused USB BOOT served where no loop looks for its GAMELOOP (the menu's own load
       above): this menu is already where it leads */
    usbint_boot_refused = 0;

    uint8_t cmd = 0;
    uint8_t menu_reload = 0;
    uint64_t btime = 0;
    uint32_t filesize=0;
    printf("test sram\n");
    while(!sram_reliable()) cli_entrycheck();
    printf("ok\n");
//while(1) {
//  delay_ms(1000);
//  printf("Estimated SNES master clock: %ld Hz\n", get_snes_sysclk());
//}
  //sram_hexdump(SRAM_MENU_ADDR, 0x400);
    while(!cmd) {
      /* tell the menu we're ready to accept commands. Clear MCU_CMD FIRST: the menu
         writes its next command the moment it sees the ready (wait_mcu_ready, chained
         commands), and a clear that lands after the ready wipes that command while
         the ready reads as its completion. */
      snes_set_mcu_cmd(0);
      snescmd_writebyte(MCU_CMD_RDY, SNESCMD_SNES_CMD);
      cmd=menu_main_loop();
      /* acknowledge command */
      echo_mcu_cmd();
      printf("cmd: %d\n", cmd);
      status_save_from_menu();
      netblk_pal_refresh();   /* NB_CAP2_PAL from the STS just read (a menu that booted writes ST_IS_PAL) */
      uart_putc('-');
      menucmd_fmv_gate(cmd);
      module_gate(cmd);    /* a card module borrows the sort cache: any other command unloads it */
      switch(cmd) {
        case SNES_CMD_LOADROM:
        case SNES_CMD_LOADLAST:
        case SNES_CMD_LOADFAVORITE:
        case SNES_CMD_LOAD_AUTOBOOT:
        case SNES_CMD_HWTEST_BOOT:
#ifdef CONFIG_SNESAMP
        case SNES_CMD_SNESAMP:
#endif
          netblk_loading(1);       /* a host sees a game coming, not the menu (netblk.h, STATE) */
          filesize = menucmd_launch_rom(cmd);
          if(!filesize) {          /* aborted: NACK sent, stay in the menu loop */
            netblk_loading(0);
            cmd = 0;
          }
          break;
        case SNES_CMD_SETRTC:
          /* get time from RAM */
          btime = snescmd_gettime();
          /* set RTC */
          set_bcdtime(btime);
          set_fpga_time(btime);
          cmd=0; /* stay in menu loop */
          break;
        case SNES_CMD_SYSINFO:
          /* go to sysinfo loop */
          sysinfo_loop();
          cmd=0; /* stay in menu loop */
          break;
        case SNES_CMD_LOADSPC:
          /* load SPC file */
          get_selected_name(file_lfn);
          printf("Selected name: %s\n", file_lfn);
          filesize = load_spc(file_lfn, SRAM_SPC_DATA_ADDR, SRAM_SPC_HEADER_ADDR);
          cmd=0; /* stay in menu loop */
          break;
        case SNES_CMD_RESET:
          /* process RESET request from SNES */
          printf("RESET requested by SNES\n");
          snes_reset_pulse();
          menu_sfx_silence();
          cmd=0; /* stay in menu loop */
          break;
/*        case SNES_CMD_SET_ALLOW_PAIR:
          cfg_set_pair_mode_allowed(snes_get_mcu_param() & 0xff);
          break;
        case SNES_CMD_SELECT_FILE:
          menu_cmd_select_file();
          cmd=0;
          break;
        case SNES_CMD_SELECT_LAST_FILE:
          menu_cmd_select_last_file();
          cmd=0;
          break;*/
        case SNES_CMD_READDIR:
          menu_cmd_readdir();
          cmd=0; /* stay in menu loop */
          break;
        case SNES_CMD_GAMELOOP:
          /* enter game loop immediately */
          break;
        case SNES_CMD_SAVE_CFG:
          /* save config */
          cfg_get_from_menu();
          cic_init(CFG.pair_mode_allowed);
          if(CFG.pair_mode_allowed && cic_state == CIC_SCIC) {
            delay_ms(100);
            if(get_cic_state() == CIC_PAIR) {
              cic_pair(CFG.vidmode_menu, CFG.vidmode_menu);
            }
          }
          cic_videomode(CFG.vidmode_menu);
          fpga_set_dac_boost(CFG.msu_volume_boost);
          cfg_save();
          netblk_cfg();
          /* re-dump favorites so a just-toggled SortFavorites takes effect the next
             time the list opens (the dump honors CFG.sort_favorites). */
          STM.num_favorite_games = cfg_dump_listed_games_for_snes(FAVORITES_FILE, SRAM_FAVORITEGAMES_ADDR, 0);
          status_load_to_menu();
          /* Text outline / AA moved: re-apply the font edge remap right here.
             theme_font_edges() keeps a pristine copy of the font in PSRAM, so it
             can put an edge BACK -- this used to need a full menu reload, which
             dropped the user out of the settings screen they were standing in.
             The menu re-uploads the font to VRAM on its side once we are back at
             CMD_MCU_RDY; see menu_font_refresh in snes/menu.a65. */
          if(theme_font_edges_stale()) theme_font_edges();
          cmd=0; /* stay in menu loop */
          break;
        case SNES_CMD_LED_BRIGHTNESS:
          cfg_get_from_menu();
          led_set_brightness(CFG.led_brightness);
          cmd=0;
          break;
        case SNES_CMD_REMOVE_RECENT_ROM:
        case SNES_CMD_REMOVE_FAVORITE_ROM:
          menuovl_cmd(cmd);   /* drop the entry, republish the list (menuovl.c) */
          cmd=0; /* stay in menu loop */
          break;
        case SNES_CMD_CLR_AUTOBOOT_ROM:
          printf("Clear autoboot ROM\n");
          cfg_clr_autoboot_rom();
          STM.autoboot_enabled = 0;
          status_load_to_menu();
          cmd=0; /* stay in menu loop */
          break;
        default:
          cmd = menucmd_dispatch(cmd, &menu_reload);
          break;
      }
    }
    if(menu_reload) {
      /* reload menu.bin from SD (outer loop).  The console is held in reset from HERE, as it
         is on the way back from a game, not only at the end of the load: the load streams
         the image over the one the menu is running from, and the SD DMA takes the memory
         bus while it does, so a console left running executes whatever the bus holds for as
         long as the load takes -- and it can write banks $F0-$FF.  Not the tour's
         hand-over: that one waits in WRAM and is never reset. */
      if(!menu_handoff) snes_reset(1);
      continue;
    }
    printf("loaded %lu bytes\n", filesize);
    printf("cmd was %x, going to snes main loop\n", cmd);

    /* clear SNES cmd */
  game_start:
    snes_set_mcu_cmd(0);
    /* a USB BOOT whose load was refused (usbinterface.c): the menu again, as on a game's exit,
       the console still held in reset by the BOOT */
    if(usbint_boot_refused) {
      usbint_boot_refused = 0;
      continue;
    }
    /* every way into a game passes here: a menu launch, autoboot, USB BOOT (from the menu, or
       from inside a game: the two loops below come back here with the game it loaded) */
    netblk_game(file_lfn);
    hwtest_watch_begin();

#ifdef CONFIG_SNESAMP
    if(romprops.has_snesamp) {
      while(!snesamp_loop());
      prepare_reset();
      continue;
    }
#endif

    if(romprops.has_msu1) {
      int msu_out;
      while(!(msu_out = msu1_loop()));
      if(msu_out == 2) goto game_start;
      if(romprops.has_xc) xc_report();
      /* An MSU-1 game runs its own loop instead of the one below, so the
         reset-to-menu flag has to be raised HERE too: msu1_loop only ever
         returns 1 for a long reset or the $81 combo, i.e. exactly the two
         cases the normal loop flags. Without it the menu boots with
         ST_RESET_TO_MENU_ACTIVE = 0 and never runs filesel_nav_last, so
         "Reset to menu" Folder/ROM silently degrades to the root folder on
         every MSU-1 title. */
      STM.reset_to_menu_active = (CFG.reset_to_menu >= 2) ? 1 : 0;
      prepare_reset();
      continue;
    }

    cmd=0;
    int loop_ticks = getticks();
    uint8_t usb_cmd = 0;
// uint8_t snes_res;
#ifdef GBC_WEDGE_DIAG
    wd_loop_enter();
#endif
    while(LOOP_FPGA_TEST() == FPGA_TEST_TOKEN) {
      cli_entrycheck();
      //usb upload/boot/lock
      WD_SITE(WD_SITE_USBINT);
      usb_cmd |= usbint_handler();
      netblk_gblink_watch();   /* a host gone quiet lets go of the Game Boy link port (netblk.c) */
      hook_gate_poll();        /* the savestate handler only while the pad holds a gesture (savestate.c) */
      /* a USB BOOT loaded another game under this loop (it left this one first, usbinterface.c):
         its GAME_START, and the loop that game needs */
      if (usb_cmd == SNES_CMD_GAMELOOP) goto game_start;
      /* internet radio in the BS-X Town (radio.h): the DAC's pump, every turn (no-op without a session) */
      radio_game_service();
      /* the RetroAchievements unlock sound the host asks for (netblk.h RA_SFX; ~100 ms gate inside) */
      netblk_ra_sfx_poll();
      /* Link Play (netblk.h, LPARM): the host's block, the ROM's CRC32 it asked for; leaving
         the game is the reset to the menu, served below */
      if(linkplay_poll()) usb_cmd = SNES_CMD_RESET_TO_MENU;
      /* Xeno Crisis on the Mk.III without an MSU-1 pack: answer the mixer's music packets */
      if(romprops.has_xc) xc_poll();
      hwtest_watch();

//        sleep_ms(250);
      /* NES in-game debug snapshot ("NDBG" @ PSRAM 0x400100): PC/regs do
         6502 + contadores da bridge, lidos da config-bus (grupo 0x04) e
         publicados 1x/iteracao.  No-op sem .nes; bounded (ver nes.c). */
      WD_SITE(WD_SITE_NES_DBG);
      nes_dbg_publish();
      
      // loop if we are in the middle of a reset
      if (usbint_server_reset()) continue;
      
      WD_SITE(WD_SITE_RESET);
      if(reset_changed) {
        printf("reset\n");
        reset_changed = 0;
// TODO have FPGA automatically reset SRTC on detected reset
        fpga_reset_srtc_state();
        radio_game_reset();        /* the console reset took the DAC's fetcher with it */
        netblk_ra_sfx_reset();     /* ... and an unlock sound it cut in the middle */
      }
      uint8_t resetState = get_snes_reset_state();
      if(resetState == SNES_RESET_LONG) {
        STM.reset_to_menu_active = (CFG.reset_to_menu >= 2) ? 1 : 0;
        if(romprops.has_xc) xc_report();
        prepare_reset();
        break;
      } else {
        if (resetState == SNES_RESET_SHORT) {
          resetButtonState = 1;
          snes_reset_held();       /* the console is held (get_snes_reset_state): Town mapping, savestate handler */
        }
        
        if(getticks() > loop_ticks + 25) {
          loop_ticks = getticks();
          /* BS-X over-the-air download bridge (bounded; only for the Town / mapper 3) */
          if(romprops.mapper_id == 3) {
            bsx_dl_service();
            radio_town_poll();     /* the host asks for the radio in the Town (radio.h) */
          }
          /* 256 PSRAM reads (~5 ms): every pass, it made each USB command wait
             half of that on average before the cart even looked at it. It
             only drives the ready LED here; the autosave asks for itself. */
          WD_SITE(WD_SITE_SRAM_REL);
          sram_reliable();
          WD_SITE(WD_SITE_CIC_PRINT);
          WD_SITE(WD_SITE_SNES_LOOP);
          cmd=snes_main_loop();
          if (usb_cmd && !cmd) cmd = usb_cmd;
          if(cmd) {
#ifdef GBC_WEDGE_DIAG
            wd_cmd(cmd);
#endif
            WD_SITE(WD_SITE_CMD_SERVE);
            printf("snes loop cmd=%02x\n", cmd);
            /* in-game shell / overlay commands are served by the shared dispatcher
               (snes.c), which the parallel MSU-1 loop calls too -- one body, so the
               two loops cannot drift. Only loop-specific arms remain below. */
            if(game_cmd_serve(cmd)) usb_cmd = 0;
            else switch(cmd) {
              case SNES_CMD_RESET_LOOP_PASS:
              case SNES_CMD_RESET_LOOP_FAIL:
                usb_cmd = 0;
                snes_reset_loop();
                break;
              case SNES_CMD_RESET:
                usb_cmd = 0;
                // also force full ROM reset if we used button combination
                resetButtonState = 1;
                snes_reset_pulse();
                break;
              case SNES_CMD_RESET_TO_MENU:
                usb_cmd = 0;
                STM.reset_to_menu_active = (CFG.reset_to_menu >= 2) ? 1 : 0;
                if(romprops.has_xc) xc_report();
                prepare_reset();
                goto snes_loop_out;
              case SNES_CMD_COMBO_TRANSITION:
                usb_cmd = 0;
                load_rom(file_lfn, SRAM_ROM_ADDR, LOADROM_WITH_COMBO | LOADROM_WITH_RESET);
                break;
              default:
                printf("unknown cmd: %02x\n", cmd);
                break;
            }
            WD_SITE(WD_SITE_ACK_CMD);
            snes_set_mcu_cmd(0);
          }
        }
      }
    }
    /* fpga test fail: panic */
    snes_loop_out:
    if(fpga_test() != FPGA_TEST_TOKEN){
      led_panic(LED_PANIC_FPGA_DEAD);
    }
#ifdef GBC_WEDGE_DIAG
    wd_loop_exit();
#endif
    /* else reset */
  }
}
