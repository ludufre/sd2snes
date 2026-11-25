/* Host shim for src/cic.h (run_sysinfo.sh) */
#ifndef HOST_SYSINFO_CIC_H
#define HOST_SYSINFO_CIC_H
enum cicstates { CIC_OK = 0, CIC_FAIL, CIC_PAIR, CIC_SCIC };
enum cicstates get_cic_state(void);
char *get_cic_statefriendlyname(enum cicstates state);
#endif
