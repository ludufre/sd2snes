# Card overlay 6, /sd2snes/ovl6.<img|im3|stm>: the menu's one-off actions that need no other
# overlay (menuaux.c, one entry for the lot).  Veneers: ovl/stub6.c.  The variables:
# ovl/ovl1.mk.
OVL6_SRC = menuaux.c
OVL6_RENAME = menuaux_cmd
# config.yml -> CFG, once per power-on before the first menu load (cfgload.c)
OVL6_SRC += cfgload.c
OVL6_RENAME += cfg_load
OVL6_RENAME += bgspc_aux
OVL6_BSS = 0
