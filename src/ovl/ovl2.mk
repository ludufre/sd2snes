# Card overlay 2, /sd2snes/ovl2.<img|im3|stm>, loaded in place of ovl1 (one image at a time):
# the patch dialog (scan, list, Slot B picker, the per-ROM patch sidecar) and the patch
# restage of a list launch, the patched-ROM export and a deleted ROM's sidecars, the saves
# screen's actions and its cloud column, the context menu's one-off actions, the online rooms'
# menu commands.
# Veneers: ovl/stub2.c.  The variables: ovl/ovl1.mk.
OVL2_SRC = patchui.c patchmeta.c patchexp.c savesop.c cloudidx.c
OVL2_RENAME = query_ips_patches stage_patch_from_entry patchmeta_save patch_export_exists \
              patch_export_write patch_export_copy_assets patch_unlink_rom_assets \
              saves_command
# the menu's one-off actions on a browser or list entry and the patch dialog's (menuovl.c, one
# entry for the lot) and the list edits only they make (cfglist.c)
OVL2_SRC += menuovl.c cfglist.c
OVL2_RENAME += menuovl_cmd
# the online rooms' menu commands: the game a room is asked for (SNES_CMD_LINK_GAME) and the
# fingerprint a context menu holds against the Link's Link Play list (SNES_CMD_LINK_FP)
OVL2_SRC += linkmenu.c
OVL2_RENAME += link_game_from link_fp_from
# the MSU-1 pack list that follows the patch dialog (made by the patch query), and the pick
# at LOADROM
OVL2_SRC += msupack.c msupackname.c
OVL2_RENAME += msupack_pick
OVL2_BSS = 16
