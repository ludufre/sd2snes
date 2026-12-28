/*----------------------------------------------------------------------------
 *      U S B  -  K e r n e l
 *----------------------------------------------------------------------------
 * Name:    usbhw.c
 * Purpose: USB Hardware Layer Module for NXP's LPC17xx MCU
 * Version: V1.20
 *----------------------------------------------------------------------------
 *      This software is supplied "AS IS" without any warranties, express,
 *      implied or statutory, including but not limited to the implied
 *      warranties of fitness for purpose, satisfactory quality and
 *      noninfringement. Keil extends you a royalty-free right to reproduce
 *      and distribute executable files created using this software for use
 *      on NXP Semiconductors LPC family microcontroller devices only. Nothing 
 *      else gives you the right to use this software.
 *
 * Copyright (c) 2009 Keil - An ARM Company. All rights reserved.
 *----------------------------------------------------------------------------
 * History:
 *          V1.20 Added USB_ClearEPBuf
 *          V1.00 Initial Version
 *----------------------------------------------------------------------------*/
#include <arm/bits.h>

#include "config.h"
#include "uart.h"
#include "timer.h"

#include "usb.h"
#include "usbcfg.h"
#include "usbreg.h"
#include "usbhw.h"
#include "usbcore.h"
#include "usbuser.h"
#include "cdcuser.h"


#if defined (  __CC_ARM__  )
#pragma diag_suppress 1441
#endif


#define EP_MSK_CTRL 0x0001      /* Control Endpoint Logical Address Mask */
#define EP_MSK_BULK 0xC924      /* Bulk Endpoint Logical Address Mask */
#define EP_MSK_INT  0x4492      /* Interrupt Endpoint Logical Address Mask */
#define EP_MSK_ISO  0x1248      /* Isochronous Endpoint Logical Address Mask */


#if USB_DMA

#pragma arm section zidata = "USB_RAM"
uint32_t UDCA[USB_EP_NUM];                     /* UDCA in USB RAM */
uint32_t DD_NISO_Mem[4*DD_NISO_CNT];           /* Non-Iso DMA Descriptor Memory */
uint32_t DD_ISO_Mem [5*DD_ISO_CNT];            /* Iso DMA Descriptor Memory */
#pragma arm section zidata
uint32_t udca[USB_EP_NUM];                     /* UDCA saved values */

uint32_t DDMemMap[2];                          /* DMA Descriptor Memory Usage */

#endif


/*
 *  Get Endpoint Physical Address
 *    Parameters:      EPNum: Endpoint Number
 *                       EPNum.0..3: Address
 *                       EPNum.7:    Dir
 *    Return Value:    Endpoint Physical Address
 */

uint32_t EPAdr (uint32_t EPNum) {
  uint32_t val;

  val = (EPNum & 0x0F) << 1;
  if (EPNum & 0x80) {
    val += 1;
  }
  return (val);
}


/* Every wait on the device controller is bounded: an SIE command completes in a few
   microseconds, so a bit that never comes means the controller is in a state no host
   will get it out of, and an endless loop here (often inside the USB interrupt) would
   take the whole USB server with it -- only a power cycle freed it. ~2 ms at 96 MHz. */
#define USB_SPIN 200000

static uint8_t usbwd_on;   /* set by USB_Init: the controller is powered (USB_Watchdog) */

static int usb_wait_dev(uint32_t bit) {
  for (uint32_t n = USB_SPIN; n; n--) {
    if (LPC_USB->USBDevIntSt & bit) return 1;
  }
  return 0;
}

/*
 *  Write Command
 *    Parameters:      cmd:   Command
 *    Return Value:    None
 */

void WrCmd (uint32_t cmd) {

  LPC_USB->USBDevIntClr = CCEMTY_INT;
  LPC_USB->USBCmdCode = cmd;
  usb_wait_dev(CCEMTY_INT);
}


/*
 *  Write Command Data
 *    Parameters:      cmd:   Command
 *                     val:   Data
 *    Return Value:    None
 */

void WrCmdDat (uint32_t cmd, uint32_t val) {

  LPC_USB->USBDevIntClr = CCEMTY_INT;
  LPC_USB->USBCmdCode = cmd;
  usb_wait_dev(CCEMTY_INT);
  LPC_USB->USBDevIntClr = CCEMTY_INT;
  LPC_USB->USBCmdCode = val;
  usb_wait_dev(CCEMTY_INT);
}


/*
 *  Write Command to Endpoint
 *    Parameters:      cmd:   Command
 *                     val:   Data
 *    Return Value:    None
 */

void WrCmdEP (uint32_t EPNum, uint32_t cmd){

  LPC_USB->USBDevIntClr = CCEMTY_INT;
  LPC_USB->USBCmdCode = CMD_SEL_EP(EPAdr(EPNum));
  usb_wait_dev(CCEMTY_INT);
  LPC_USB->USBDevIntClr = CCEMTY_INT;
  LPC_USB->USBCmdCode = cmd;
  usb_wait_dev(CCEMTY_INT);
}


/*
 *  Read Command Data
 *    Parameters:      cmd:   Command
 *    Return Value:    Data Value
 */

uint32_t RdCmdDat (uint32_t cmd) {

  LPC_USB->USBDevIntClr = CCEMTY_INT | CDFULL_INT;
  LPC_USB->USBCmdCode = cmd;
  usb_wait_dev(CDFULL_INT);
  return (LPC_USB->USBCmdData);
}


/*
 *  USB Initialize Function
 *   Called by the User to initialize USB
 *    Return Value:    None
 */

void USB_Init (void) {

  LPC_SC->PCONP |= (1UL<<31);                /* USB PCLK -> enable USB Per.       */

 /* disable pull-up on fake USB_CONNECT pin, set P1.30 function to VBUS */
#ifdef CONFIG_USB_VBUS_INTERNAL
  /* VBUS function off: the controller then sees VBUS high. It ignores bus resets while
     VBUS is low, and the Mk.III's VBUS pin reads low (see config-mk3) */
  GPIO_MODE_IN(USB_VBUSREG, USB_VBUSBIT);
#else
  GPIO_MODE_AF(USB_VBUSREG, USB_VBUSBIT, 2);
#endif
  GPIO_PULLNONE(USB_VBUSREG, USB_VBUSBIT);
  GPIO_PULLNONE(USB_CONNREG, USB_CONNBIT);

  /* P0.29 D+, P0.30 D- */
  GPIO_MODE_AF(USB_DPLUSREG, USB_DPLUSBIT, 1);
  GPIO_MODE_AF(USB_DMINUSREG, USB_DMINUSBIT, 1);

  LPC_USB->USBClkCtrl = 0x12;                /* Dev, PortSel, AHB clock enable */
  while ((LPC_USB->USBClkSt & 0x12) != 0x12);
  NVIC_EnableIRQ(USB_IRQn);               /* enable USB interrupt */
  USB_Reset();
  USB_SetAddress(0);
  USB_CONNREG->FIOCLR = BV(USB_CONNBIT);
  BITBAND(USB_CONNREG->FIODIR, USB_CONNBIT) = 1;
  usbwd_on = 1;
}


/*
 *  USB Connect Function
 *   Called by the User to Connect/Disconnect USB
 *    Parameters:      con:   Connect/Disconnect
 *    Return Value:    None
 */

void USB_Connect (uint32_t con) {
  WrCmdDat(CMD_SET_DEV_STAT, DAT_WR_BYTE(con ? DEV_CON : 0));
  if(con) {
    BITBAND(USB_CONNREG->FIOSET, USB_CONNBIT) = 1;
  } else {
    BITBAND(USB_CONNREG->FIOCLR, USB_CONNBIT) = 1;
  }
}

/*
 * IRQ disable/enable wrapper
 */

void USB_EnableIRQ() {
  NVIC_EnableIRQ(USB_IRQn);
}
void USB_DisableIRQ() {
  NVIC_DisableIRQ(USB_IRQn);
}

/*
 *  The interrupt off for as long as it takes, whatever the watchdog below thinks of that:
 *  the music player (snesamp.c) borrows the RAM that has a USB buffer in it. USB_Release()
 *  gets what USB_Hold() returned: a PUT that waits for its command keeps the interrupt off.
 */
uint32_t USB_Hold(void) {
  uint32_t irq = NVIC_GetEnableIRQ(USB_IRQn);
  usbwd_on = 0;
  NVIC_DisableIRQ(USB_IRQn);
  return irq;
}
void USB_Release(uint32_t irq) {
  usbwd_on = 1;
  if (irq) NVIC_EnableIRQ(USB_IRQn);
}

/*
 *  USB Reset Function
 *   Called automatically on USB Reset
 *    Return Value:    None
 */

void USB_Reset (void) {
#if USB_DMA
  uint32_t n;
#endif
  /* A reset taken late (the interrupt was masked or busy when it came) can find the
     host's next SETUP already in EP0: the host only sends it after the reset. Clearing
     its interrupt with the rest lost it, and the host then got NAKs on that control
     transfer forever (the host side has no timeout on enumeration). Keep it. */
  uint32_t keep = 0;
  if (LPC_USB->USBEpIntSt & 1) {
    WrCmd(CMD_SEL_EP(0));
    if ((RdCmdDat(DAT_SEL_EP(0)) & (EP_SEL_STP | EP_SEL_F)) == (EP_SEL_STP | EP_SEL_F)) keep = 1;
  }

  LPC_USB->USBEpInd = 0;
  LPC_USB->USBMaxPSize = USB_MAX_PACKET0;
  LPC_USB->USBEpInd = 1;
  LPC_USB->USBMaxPSize = USB_MAX_PACKET0;
  usb_wait_dev(EP_RLZED_INT);

  LPC_USB->USBEpIntClr  = 0xFFFFFFFF & ~keep;
  LPC_USB->USBEpIntEn   = 0xFFFFFFFF ^ USB_DMA_EP;
  
  //saturnu
//	LPC_USB->USBEpIntEn |= (1 << 4); //EP2RX
//	LPC_USB->USBEpIntEn |= (1 << 5); //EP2TX
  LPC_USB->USBDevIntClr = 0xFFFFFFFF;
  LPC_USB->USBDevIntEn  = DEV_STAT_INT    | EP_SLOW_INT     | //(1 << 6) | (1 << 7) |
               (USB_SOF_EVENT   ? FRAME_INT : 0) |
               (USB_ERROR_EVENT ? ERR_INT   : 0);

//enable 3 9 9 

//saturnu
//enable bulk in interrupt on nak
//  WrCmdDat(CMD_SET_MODE, DAT_WR_BYTE(INAK_BI));

//test call first interrupt manually and let in transaction interrupt fire the next one automatically

/* INAK_BI 0x20 bit 5
0 Only successful transactions generate an interrupt.
1 Both successful and NAKed IN transactions generate interrupts
*/


#if USB_DMA
  LPC_USB->USBUDCAH   = USB_RAM_ADR;
  LPC_USB->USBDMARClr = 0xFFFFFFFF;
  LPC_USB->USBEpDMADis  = 0xFFFFFFFF;
  LPC_USB->USBEpDMAEn   = USB_DMA_EP;
  LPC_USB->USBEoTIntClr = 0xFFFFFFFF;
  LPC_USB->USBNDDRIntClr = 0xFFFFFFFF;
  LPC_USB->USBSysErrIntClr = 0xFFFFFFFF;
  LPC_USB->USBDMAIntEn  = 0x00000007;
  DDMemMap[0] = 0x00000000;
  DDMemMap[1] = 0x00000000;
  for (n = 0; n < USB_EP_NUM; n++) {
    udca[n] = 0;
    UDCA[n] = 0;
  }
#endif
}


/*
 *  USB Suspend Function
 *   Called automatically on USB Suspend
 *    Return Value:    None
 */

void USB_Suspend (void) {
  /* Performed by Hardware */
}


/*
 *  USB Resume Function
 *   Called automatically on USB Resume
 *    Return Value:    None
 */

void USB_Resume (void) {
  /* Performed by Hardware */
}


/*
 *  USB Remote Wakeup Function
 *   Called automatically on USB Remote Wakeup
 *    Return Value:    None
 */

void USB_WakeUp (void) {

  if (USB_DeviceStatus & USB_GETSTATUS_REMOTE_WAKEUP) {
    WrCmdDat(CMD_SET_DEV_STAT, DAT_WR_BYTE(DEV_CON));
  }
}


/*
 *  USB Remote Wakeup Configuration Function
 *    Parameters:      cfg:   Enable/Disable
 *    Return Value:    None
 */

void USB_WakeUpCfg (uint32_t cfg) {
  /* Not needed */
}


/*
 *  USB Set Address Function
 *    Parameters:      adr:   USB Address
 *    Return Value:    None
 */

void USB_SetAddress (uint32_t adr) {
  WrCmdDat(CMD_SET_ADDR, DAT_WR_BYTE(DEV_EN | adr)); /* Don't wait for next */
  WrCmdDat(CMD_SET_ADDR, DAT_WR_BYTE(DEV_EN | adr)); /*  Setup Status Phase */
}


/*
 *  USB Configure Function
 *    Parameters:      cfg:   Configure/Deconfigure
 *    Return Value:    None
 */

void USB_Configure (uint32_t cfg) {

  WrCmdDat(CMD_CFG_DEV, DAT_WR_BYTE(cfg ? CONF_DVICE : 0));

  LPC_USB->USBReEp = 0x00000003;
  usb_wait_dev(EP_RLZED_INT);
  LPC_USB->USBDevIntClr = EP_RLZED_INT;
}


/*
 *  Configure USB Endpoint according to Descriptor
 *    Parameters:      pEPD:  Pointer to Endpoint Descriptor
 *    Return Value:    None
 */

void USB_ConfigEP (USB_ENDPOINT_DESCRIPTOR *pEPD) {
  uint32_t num;

  num = EPAdr(pEPD->bEndpointAddress);
  LPC_USB->USBReEp |= (1 << num);
  LPC_USB->USBEpInd = num;
  LPC_USB->USBMaxPSize = pEPD->wMaxPacketSize;
  usb_wait_dev(EP_RLZED_INT);
  LPC_USB->USBDevIntClr = EP_RLZED_INT;
}


/*
 *  Set Direction for USB Control Endpoint
 *    Parameters:      dir:   Out (dir == 0), In (dir <> 0)
 *    Return Value:    None
 */

void USB_DirCtrlEP (uint32_t dir) {
  /* Not needed */
}


/*
 *  Enable USB Endpoint
 *    Parameters:      EPNum: Endpoint Number
 *                       EPNum.0..3: Address
 *                       EPNum.7:    Dir
 *    Return Value:    None
 */

void USB_EnableEP (uint32_t EPNum) {
  WrCmdDat(CMD_SET_EP_STAT(EPAdr(EPNum)), DAT_WR_BYTE(0));
}


/*
 *  Disable USB Endpoint
 *    Parameters:      EPNum: Endpoint Number
 *                       EPNum.0..3: Address
 *                       EPNum.7:    Dir
 *    Return Value:    None
 */

void USB_DisableEP (uint32_t EPNum) {
  WrCmdDat(CMD_SET_EP_STAT(EPAdr(EPNum)), DAT_WR_BYTE(EP_STAT_DA));
}


/*
 *  Reset USB Endpoint
 *    Parameters:      EPNum: Endpoint Number
 *                       EPNum.0..3: Address
 *                       EPNum.7:    Dir
 *    Return Value:    None
 */

void USB_ResetEP (uint32_t EPNum) {
  WrCmdDat(CMD_SET_EP_STAT(EPAdr(EPNum)), DAT_WR_BYTE(0));
}


/*
 *  Set Stall for USB Endpoint
 *    Parameters:      EPNum: Endpoint Number
 *                       EPNum.0..3: Address
 *                       EPNum.7:    Dir
 *    Return Value:    None
 */

void USB_SetStallEP (uint32_t EPNum) {
  WrCmdDat(CMD_SET_EP_STAT(EPAdr(EPNum)), DAT_WR_BYTE(EP_STAT_ST));
}


/*
 *  Clear Stall for USB Endpoint
 *    Parameters:      EPNum: Endpoint Number
 *                       EPNum.0..3: Address
 *                       EPNum.7:    Dir
 *    Return Value:    None
 */

void USB_ClrStallEP (uint32_t EPNum) {
  WrCmdDat(CMD_SET_EP_STAT(EPAdr(EPNum)), DAT_WR_BYTE(0));
}


/*
 *  Clear USB Endpoint Buffer
 *    Parameters:      EPNum: Endpoint Number
 *                       EPNum.0..3: Address
 *                       EPNum.7:    Dir
 *    Return Value:    None
 */

void USB_ClearEPBuf (uint32_t EPNum) {
  WrCmdEP(EPNum, CMD_CLR_BUF);
}


/*
 *  Read USB Endpoint Data
 *    Parameters:      EPNum: Endpoint Number
 *                       EPNum.0..3: Address
 *                       EPNum.7:    Dir
 *                     pData: Pointer to Data Buffer
 *    Return Value:    Number of bytes read
 */

uint32_t USB_ReadEP (uint32_t EPNum, uint8_t *pData) {
  uint32_t cnt, n;

  LPC_USB->USBCtrl = ((EPNum & 0x0F) << 2) | CTRL_RD_EN;

  /* bounded: a packet that is not there (the buffer went with a bus reset) reads as none */
  for (n = USB_SPIN; ; n--) {
    cnt = LPC_USB->USBRxPLen;
    if (cnt & PKT_RDY) break;
    if (!n) {
      LPC_USB->USBCtrl = 0;
      return 0;
    }
  }
  cnt &= PKT_LNGTH_MASK;

  for (n = 0; n < (cnt + 3) / 4; n++) {
    *((uint32_t *)pData) = LPC_USB->USBRxData;
    pData += 4;
  }
  LPC_USB->USBCtrl = 0;

  if (((EP_MSK_ISO >> EPNum) & 1) == 0) {   /* Non-Isochronous Endpoint */
    WrCmdEP(EPNum, CMD_CLR_BUF);
  }

  return (cnt);
}


/*
 *  Write USB Endpoint Data
 *    Parameters:      EPNum: Endpoint Number
 *                       EPNum.0..3: Address
 *                       EPNum.7:    Dir
 *                     pData: Pointer to Data Buffer
 *                     cnt:   Number of bytes to write
 *    Return Value:    Number of bytes written
 */

uint32_t USB_WriteEP (uint32_t EPNum, uint8_t *pData, uint32_t cnt) {
  uint32_t n;

  LPC_USB->USBCtrl = ((EPNum & 0x0F) << 2) | CTRL_WR_EN;

  LPC_USB->USBTxPLen = cnt;

  for (n = 0; n < (cnt + 3) / 4; n++) {
    LPC_USB->USBTxData = *((uint32_t *)pData);
    pData += 4;
  }
  LPC_USB->USBCtrl = 0;
  WrCmdEP(EPNum, CMD_VALID_BUF);
  return (cnt);
}

#if USB_DMA

/* DMA Descriptor Memory Layout */
const uint32_t DDAdr[2] = { DD_NISO_ADR, DD_ISO_ADR };
const uint32_t DDSz [2] = { 16,          20         };


/*
 *  Setup USB DMA Transfer for selected Endpoint
 *    Parameters:      EPNum: Endpoint Number
 *                     pDD: Pointer to DMA Descriptor
 *    Return Value:    TRUE - Success, FALSE - Error
 */

uint32_t USB_DMA_Setup(uint32_t EPNum, USB_DMA_DESCRIPTOR *pDD) {
  uint32_t num, ptr, nxt, iso, n;

  iso = pDD->Cfg.Type.IsoEP;                /* Iso or Non-Iso Descriptor */
  num = EPAdr(EPNum);                       /* Endpoint's Physical Address */

  ptr = 0;                                  /* Current Descriptor */
  nxt = udca[num];                          /* Initial Descriptor */
  while (nxt) {                             /* Go through Descriptor List */
    ptr = nxt;                              /* Current Descriptor */
    if (!pDD->Cfg.Type.Link) {              /* Check for Linked Descriptors */
      n = (ptr - DDAdr[iso]) / DDSz[iso];   /* Descriptor Index */
      DDMemMap[iso] &= ~(1 << n);           /* Unmark Memory Usage */
    }
    nxt = *((uint32_t *)ptr);                  /* Next Descriptor */
  }

  for (n = 0; n < 32; n++) {                /* Search for available Memory */
    if ((DDMemMap[iso] & (1 << n)) == 0) {
      break;                                /* Memory found */
    }
  }
  if (n == 32) return (FALSE);              /* Memory not available */

  DDMemMap[iso] |= 1 << n;                  /* Mark Memory Usage */
  nxt = DDAdr[iso] + n * DDSz[iso];         /* Next Descriptor */

  if (ptr && pDD->Cfg.Type.Link) {
    *((uint32_t *)(ptr + 0))  = nxt;           /* Link in new Descriptor */
    *((uint32_t *)(ptr + 4)) |= 0x00000004;    /* Next DD is Valid */
  } else {
    udca[num] = nxt;                        /* Save new Descriptor */
    UDCA[num] = nxt;                        /* Update UDCA in USB */
  }

  /* Fill in DMA Descriptor */
  *(((uint32_t *)nxt)++) =  0;                 /* Next DD Pointer */
  *(((uint32_t *)nxt)++) =  pDD->Cfg.Type.ATLE |
                       (pDD->Cfg.Type.IsoEP << 4) |
                       (pDD->MaxSize <<  5) |
                       (pDD->BufLen  << 16);
  *(((uint32_t *)nxt)++) =  pDD->BufAdr;
  *(((uint32_t *)nxt)++) =  pDD->Cfg.Type.LenPos << 8;
  if (iso) {
    *((uint32_t *)nxt) =  pDD->InfoAdr;
  }

  return (TRUE); /* Success */
}


/*
 *  Enable USB DMA Endpoint
 *    Parameters:      EPNum: Endpoint Number
 *                       EPNum.0..3: Address
 *                       EPNum.7:    Dir
 *    Return Value:    None
 */

void USB_DMA_Enable (uint32_t EPNum) {
  LPC_USB->USBEpDMAEn = 1 << EPAdr(EPNum);
}


/*
 *  Disable USB DMA Endpoint
 *    Parameters:      EPNum: Endpoint Number
 *                       EPNum.0..3: Address
 *                       EPNum.7:    Dir
 *    Return Value:    None
 */

void USB_DMA_Disable (uint32_t EPNum) {
  LPC_USB->USBEpDMADis = 1 << EPAdr(EPNum);
}


/*
 *  Get USB DMA Endpoint Status
 *    Parameters:      EPNum: Endpoint Number
 *                       EPNum.0..3: Address
 *                       EPNum.7:    Dir
 *    Return Value:    DMA Status
 */

uint32_t USB_DMA_Status (uint32_t EPNum) {
  uint32_t ptr, val;
          
  ptr = UDCA[EPAdr(EPNum)];                 /* Current Descriptor */
  if (ptr == 0) 
	return (USB_DMA_INVALID);

  val = *((uint32_t *)(ptr + 3*4));            /* Status Information */
  switch ((val >> 1) & 0x0F) {
    case 0x00:                              /* Not serviced */
      return (USB_DMA_IDLE);
    case 0x01:                              /* Being serviced */
      return (USB_DMA_BUSY);
    case 0x02:                              /* Normal Completition */
      return (USB_DMA_DONE);
    case 0x03:                              /* Data Under Run */
      return (USB_DMA_UNDER_RUN);
    case 0x08:                              /* Data Over Run */
      return (USB_DMA_OVER_RUN);
    case 0x09:                              /* System Error */
      return (USB_DMA_ERROR);
  }

  return (USB_DMA_UNKNOWN);
}


/*
 *  Get USB DMA Endpoint Current Buffer Address
 *    Parameters:      EPNum: Endpoint Number
 *                       EPNum.0..3: Address
 *                       EPNum.7:    Dir
 *    Return Value:    DMA Address (or -1 when DMA is Invalid)
 */

uint32_t USB_DMA_BufAdr (uint32_t EPNum) {
  uint32_t ptr, val;

  ptr = UDCA[EPAdr(EPNum)];                 /* Current Descriptor */
  if (ptr == 0)
  {
	return ((uint32_t)(-1));                /* DMA Invalid */
  }

  val = *((uint32_t *)(ptr + 2*4));         /* Buffer Address */
  return (val);                             /* Current Address */
}


/*
 *  Get USB DMA Endpoint Current Buffer Count
 *   Number of transfered Bytes or Iso Packets
 *    Parameters:      EPNum: Endpoint Number
 *                       EPNum.0..3: Address
 *                       EPNum.7:    Dir
 *    Return Value:    DMA Count (or -1 when DMA is Invalid)
 */

uint32_t USB_DMA_BufCnt (uint32_t EPNum) {
  uint32_t ptr, val;

  ptr = UDCA[EPAdr(EPNum)];                 /* Current Descriptor */
  if (ptr == 0)
  { 
	return ((uint32_t)(-1));                /* DMA Invalid */
  }
  val = *((uint32_t *)(ptr + 3*4));         /* Status Information */
  return (val >> 16);                       /* Current Count */
}


#endif /* USB_DMA */


/*
 *  Get USB Last Frame Number
 *    Parameters:      None
 *    Return Value:    Frame Number
 */

uint32_t USB_GetFrame (void) {
  uint32_t val;

  WrCmd(CMD_RD_FRAME);
  val = RdCmdDat(DAT_RD_FRAME);
  val = val | (RdCmdDat(DAT_RD_FRAME) << 8);

  return (val);
}


/*
 *  USB watchdog, run from the SysTick (100 Hz). It reads only status registers; what it
 *  asks of the controller runs inside the USB interrupt (by pending it), never in the
 *  middle of another SIE command. A healthy link never trips either rule.
 *  (A) a device event waiting with the USB interrupt masked for 2 s: unmask it, so the
 *      bus reset a stalled transfer waits for is taken.
 *  (E) SOFs arriving but no SET_CONFIGURATION for 5 s while connected: soft-disconnect for
 *      300 ms, start the controller over (address 0, endpoints, transfer state) and
 *      reconnect. The wait doubles on every miss, up to 60 s, and starts over once
 *      configured. A host that left the device half-enumerated gets a fresh one.
 */
#define USBWD_MASK_TICKS   200   /* (A) 2 s */
#define USBWD_CFG_TICKS    500   /* (E) 5 s */
#define USBWD_GRACE_MAX   6000   /* 60 s */
#define USBWD_OFF_TICKS     30   /* 300 ms disconnected */

static volatile uint8_t usbwd_op;     /* to the interrupt: 1 = disconnect, 2 = restart and connect */
static volatile uint8_t usbwd_state;  /* 0 watching, 1 disconnect asked, 2 disconnected, 3 reconnect asked */
static tick_t usbwd_off_tick;
static tick_t usbwd_sof_tick;         /* last tick that saw a SOF */
static tick_t usbwd_unconf_tick;      /* since when the device is not configured */
static tick_t usbwd_grace = USBWD_CFG_TICKS;
static uint16_t usbwd_masked;

/* The tick of the last SOF the watchdog saw, 0 = none since boot (a host on the bus sends one
   every millisecond; one that left with the cable sends none, nor a bus reset; usbinterface.c
   usbint_host_check).  The first SOF comes long after tick 0: USB_Init runs late in the boot. */
unsigned int USB_LastSOF(void) {
  return usbwd_sof_tick;
}

static void usbwd_run(void) {
  uint8_t op = usbwd_op;
  usbwd_op = 0;
  if (op == 1) {
    USB_Connect(0);
    usbwd_off_tick = getticks();
    usbwd_state = 2;
  } else if (op == 2) {
    /* what USB_Init and the first reset leave behind, and the transfer state with it */
    LPC_USB->USBClkCtrl = 0x12;             /* device + AHB clocks, as USB_Init */
    for (uint32_t n = USB_SPIN; n && (LPC_USB->USBClkSt & 0x12) != 0x12; n--);
    LPC_SC->USBIntSt |= (1UL << 31);        /* EN_USB_INTS: the USB lines reach the NVIC */
    USB_Configure(0);
    USB_Reset();
    USB_SetAddress(0);
    USB_ResetEP(0x00);                      /* control endpoints enabled and not stalled */
    USB_ResetEP(0x80);
#if USB_RESET_EVENT
    USB_Reset_Event();
#endif
    usbwd_state = 0;
    USB_Connect(1);
  }
}

void USB_Watchdog(void) {
  if (!usbwd_on) return;
  tick_t now = getticks();

  /* SOFs since the last tick: the FRAME bit latches on each one (its interrupt is off) */
  if (LPC_USB->USBDevIntSt & FRAME_INT) {
    LPC_USB->USBDevIntClr = FRAME_INT;
    usbwd_sof_tick = now;
  }

  /* (A); a request of (E) waiting for the interrupt counts as an event too */
  if (!NVIC_GetEnableIRQ(USB_IRQn) && ((LPC_USB->USBDevIntSt & DEV_STAT_INT) || usbwd_op)) {
    if (++usbwd_masked >= USBWD_MASK_TICKS) {
      usbwd_masked = 0;
      NVIC_EnableIRQ(USB_IRQn);
    }
  } else {
    usbwd_masked = 0;
  }

  /* (E) */
  switch (usbwd_state) {
  case 0:
    if (USB_Configuration) {
      usbwd_unconf_tick = now;
      usbwd_grace = USBWD_CFG_TICKS;
    } else if (now - usbwd_sof_tick < 100 && ((USB_CONNREG->FIOPIN >> USB_CONNBIT) & 1)
               && now - usbwd_unconf_tick >= usbwd_grace) {
      usbwd_grace = (usbwd_grace * 2 > USBWD_GRACE_MAX) ? USBWD_GRACE_MAX : usbwd_grace * 2;
      usbwd_state = 1;
      usbwd_op = 1;
      NVIC_SetPendingIRQ(USB_IRQn);
    }
    break;
  case 2:
    if (now - usbwd_off_tick >= USBWD_OFF_TICKS) {
      usbwd_unconf_tick = now;           /* the new connection gets its own 5 s */
      usbwd_state = 3;
      usbwd_op = 2;
      NVIC_SetPendingIRQ(USB_IRQn);
    }
    break;
  default:   /* 1, 3: waiting for the interrupt to take the request */
    break;
  }
}

/*
 *  USB Interrupt Service Routine
 */

void USB_IRQHandler (void) {
  uint32_t disr, val, n, m;
  uint32_t episr, episrCur;

  if (usbwd_op) {                     /* the watchdog asked for a reconnect (USB_Watchdog) */
    usbwd_run();
  }

  disr = LPC_USB->USBDevIntSt;       /* Device Interrupt Status */
  /* Device Status Interrupt (Reset, Connect change, Suspend/Resume) */
  if (disr & DEV_STAT_INT) {
    LPC_USB->USBDevIntClr = DEV_STAT_INT;
    WrCmd(CMD_GET_DEV_STAT);
    val = RdCmdDat(DAT_GET_DEV_STAT);       /* Device Status */
    if (val & DEV_RST) {                    /* Reset */
      USB_Reset();
#if   USB_RESET_EVENT
      USB_Reset_Event();
#endif
    }
    if (val & DEV_CON_CH) {                 /* Connect change */
#if   USB_POWER_EVENT
      USB_Power_Event(val & DEV_CON);
#endif
    }
    if (val & DEV_SUS_CH) {                 /* Suspend/Resume */
      if (val & DEV_SUS) {                  /* Suspend */
        USB_Suspend();
#if     USB_SUSPEND_EVENT
        USB_Suspend_Event();
#endif
      } else {                              /* Resume */
        USB_Resume();
#if     USB_RESUME_EVENT
        USB_Resume_Event();
#endif
      }
    }
    /* a SETUP kept by USB_Reset (a late reset) is served now, it raises no new interrupt */
    if (!(LPC_USB->USBEpIntSt & 1)) goto isr_end;
    disr |= EP_SLOW_INT;
  }

#if USB_SOF_EVENT
  /* Start of Frame Interrupt */
  if (disr & FRAME_INT) {
    USB_SOF_Event();
  }
#endif

#if USB_ERROR_EVENT
  /* Error Interrupt */
  if (disr & ERR_INT) {
    WrCmd(CMD_RD_ERR_STAT);
    val = RdCmdDat(DAT_RD_ERR_STAT);
    USB_Error_Event(val);
  }
#endif

  /* Endpoint's Slow Interrupt */
  if (disr & EP_SLOW_INT) {
    episrCur = 0;
    episr    = LPC_USB->USBEpIntSt;
    for (n = 0; n < USB_EP_NUM; n++) {      /* Check All Endpoints */
      if (episr == episrCur) break;         /* break if all EP interrupts handled */
      if (episr & (1 << n)) {
        episrCur |= (1 << n);
        m = n >> 1;
  
        LPC_USB->USBEpIntClr = (1 << n);
        if (!usb_wait_dev(CDFULL_INT)) continue;
        val = LPC_USB->USBCmdData;
  
        if ((n & 1) == 0) {                 /* OUT Endpoint */
          if (n == 0) {                     /* Control OUT Endpoint */
            if (val & EP_SEL_STP) {         /* Setup Packet */
              if (USB_P_EP[0]) {
                USB_P_EP[0](USB_EVT_SETUP);
                continue;
              }
            }
          }
          if (USB_P_EP[m]) {
            USB_P_EP[m](USB_EVT_OUT);
          }
        } else {                            /* IN Endpoint */
          if (USB_P_EP[m]) {
            USB_P_EP[m](USB_EVT_IN);
          }
        }
      }
    }
    LPC_USB->USBDevIntClr = EP_SLOW_INT;
  }

#if USB_DMA

  if (LPC_USB->USBDMAIntSt & 0x00000001) {          /* End of Transfer Interrupt */
    val = LPC_USB->USBEoTIntSt;
    for (n = 2; n < USB_EP_NUM; n++) {      /* Check All Endpoints */
      if (val & (1 << n)) {
        m = n >> 1;
        if ((n & 1) == 0) {                 /* OUT Endpoint */
          if (USB_P_EP[m]) {
            USB_P_EP[m](USB_EVT_OUT_DMA_EOT);
          }
        } else {                            /* IN Endpoint */
          if (USB_P_EP[m]) {
            USB_P_EP[m](USB_EVT_IN_DMA_EOT);
          }
        }
      }
    }
    LPC_USB->USBEoTIntClr = val;
  }

  if (LPC_USB->USBDMAIntSt & 0x00000002) {          /* New DD Request Interrupt */
    val = LPC_USB->USBNDDRIntSt;
    for (n = 2; n < USB_EP_NUM; n++) {      /* Check All Endpoints */
      if (val & (1 << n)) {
        m = n >> 1;
        if ((n & 1) == 0) {                 /* OUT Endpoint */
          if (USB_P_EP[m]) {
            USB_P_EP[m](USB_EVT_OUT_DMA_NDR);
          }
        } else {                            /* IN Endpoint */
          if (USB_P_EP[m]) {
            USB_P_EP[m](USB_EVT_IN_DMA_NDR);
          }
        }
      }
    }
    LPC_USB->USBNDDRIntClr = val;
  }

  if (LPC_USB->USBDMAIntSt & 0x00000004) {          /* System Error Interrupt */
    val = LPC_USB->USBSysErrIntSt;
    for (n = 2; n < USB_EP_NUM; n++) {      /* Check All Endpoints */
      if (val & (1 << n)) {
        m = n >> 1;
        if ((n & 1) == 0) {                 /* OUT Endpoint */
          if (USB_P_EP[m]) {
            USB_P_EP[m](USB_EVT_OUT_DMA_ERR);
          }
        } else {                            /* IN Endpoint */
          if (USB_P_EP[m]) {
            USB_P_EP[m](USB_EVT_IN_DMA_ERR);
          }
        }
      }
    }
    LPC_USB->USBSysErrIntClr = val;
  }

#endif /* USB_DMA */

isr_end:
  return;
}

/* True when an OUT endpoint holds a packet in either buffer (Select Endpoint, no side effect).
   The caller keeps the USB interrupt off the SIE meanwhile (cdcuser.c). */
uint32_t USB_EP_OutFull(uint32_t EPNum) {
  uint32_t ep = EPAdr(EPNum);
  WrCmd(CMD_SEL_EP(ep));
  return RdCmdDat(DAT_SEL_EP(ep)) & (EP_SEL_B_1_FULL | EP_SEL_B_2_FULL);
}

/* Raise the endpoint's interrupt again, as the controller does for a packet: the ISR
   serves it as soon as the USB interrupt is enabled (cdcuser.c CDC_BulkOut_resume). */
void USB_EP_Retrigger(uint32_t EPNum) {
  LPC_USB->USBEpIntSet = 1UL << EPAdr(EPNum);
  LPC_USB->USBDevIntSet = EP_SLOW_INT;
}

/* True when the CDC bulk IN endpoint has a free buffer for the next packet. It used to
   select physical endpoint 2 (logical EP1 OUT, not realized), which always read as
   ready: CDC_block_send never waited and could write into a full IN endpoint. */
char Endpoint_IsINReady(void) {
  uint32_t ep = EPAdr(CDC_DEP_IN);
  uint8_t SelEP_Data;

  WrCmd(CMD_SEL_EP(ep));
  SelEP_Data = RdCmdDat(DAT_SEL_EP(ep));

  return (SelEP_Data & (EP_SEL_B_1_FULL | EP_SEL_B_2_FULL)) != (EP_SEL_B_1_FULL | EP_SEL_B_2_FULL);
}