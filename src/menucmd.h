/* sd2snes - menu command handlers (MCU side)
 *
 * Handlers whose body this fork rewrote live here; main.c keeps the ones still in
 * upstream's form, plus any that need one of main()'s locals (SAVE_CFG needs
 * cic_state, SETRTC needs btime).  The split keeps src/main.c close to upstream.
 */

#ifndef MENUCMD_H
#define MENUCMD_H

#include <stdint.h>

/* Runs BEFORE the menu switch, for EVERY command: stops a running info-screen
   FMV unless the command is one the info screen itself issues. */
void menucmd_fmv_gate(uint8_t cmd);

/* LOADROM / LOADLAST / LOADFAVORITE / LOAD_AUTOBOOT.  Returns the loaded size
   (the game booted -> leave the menu loop) or 0 when the load was aborted, in
   which case the NACK has already been sent and the caller stays in the menu. */
uint32_t menucmd_launch_rom(uint8_t cmd);

#define HWTEST_NOT_RUN 0
#define HWTEST_STARTED 1
#define HWTEST_REFUSED 2
uint8_t hwtest_start(void);
uint8_t hwtest_armed_start(void);

#define HWTEST_LED_DONE 1
#define HWTEST_LED_STOP 2
extern volatile uint8_t hwtest_led;
void hwtest_watch_begin(void);
void hwtest_watch(void);

/* Every other command this fork added.  Returns 0 to stay in the menu loop,
   or `cmd` to leave it -- which only the handlers that ask for a menu reload
   do (*menu_reload = 1).  An unknown command is reported and returns 0. */
uint8_t menucmd_dispatch(uint8_t cmd, uint8_t *menu_reload);

/* Boot-time epilogue of "create patched ROM": park the browser on the file the
   export just wrote.  Runs once per menu boot, after the game lists are dumped. */
void menucmd_export_boot_nav(uint8_t firstboot);

/* Stage where the browser should come back to after a menu reload: `path` = the
   full SD path of the item that was acted on, or NULL to reopen the folder the
   browser is currently sitting in with no item selected.  Public because the
   SAVE_CFG handler (main.c) reloads too, when a font-edge toggle moved. */
void browser_pos_save(const char *path);
/* drop dead Recents / Favorites entries and republish both lists to the menu */
void revalidate_game_lists(void);

/* Where a command's target comes from: cover, info screen, autoboot, favorites, cheats and
   delete each exist in a browser flavour and one per game list (menucmd.c; menuovl.c uses
   them too).  sel_name puts the target's path in file_lfn (raw = keep a list entry's
   "<rom>\t<patch>" tag), sel_sidecar returns the name its .srm/.yml are keyed off. */
typedef enum { SEL_BROWSER, SEL_RECENT, SEL_FAV } sel_src_t;
const uint8_t *sel_list(sel_src_t s);
uint8_t sel_index(sel_src_t s);
void sel_name(sel_src_t s, int raw);
char *sel_sidecar(sel_src_t s);
/* the menu's optional power-on intro (SNESCMD_BOOT_CLIP): an msu1conv video, its sound intro.pcm */
#define INTRO_MSU_FILENAME "/sd2snes/intro.msu"

/* 1 = the next menu load boots ONBOARDING_FILENAME (the first-boot tour ROM). */
extern uint8_t onboarding_pending;
/* 1 = the next menu load hands the console over without a reset (the tour asked for it
   with CMD_ONBOARDING_DONE; see SNESCMD_MENU_HANDOFF). */
extern uint8_t menu_handoff;

#endif
