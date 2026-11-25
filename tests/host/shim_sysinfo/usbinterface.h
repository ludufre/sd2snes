/* Host shim for src/usbinterface.h (run_sysinfo.sh): the USB server's "a command that uses the
   card is queued or running", set by the case */
#ifndef HOST_SYSINFO_USBINTERFACE_H
#define HOST_SYSINFO_USBINTERFACE_H
int usbint_server_card_busy(void);
int usbint_server_busy(void);
#endif
