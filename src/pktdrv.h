#ifndef PKTDRV_H
#define PKTDRV_H

#include <dos.h>
#include <i86.h>
#include <string.h>

#define PKT_INT       0x60
#define RX_BUF_SIZE   1514

extern unsigned char  rxBuf[RX_BUF_SIZE];
extern volatile unsigned int  rxLen;
extern volatile unsigned char rxReady;
extern unsigned char  localMac[6];

/* ASM callback (defined in PKTCB.ASM) */
extern void pktcb_setds( void );
extern void __far pktcb_upcall( void );

int  pktdrv_init( void );
void pktdrv_shutdown( void );
int  pktdrv_send( const void far *buf, unsigned int len );
int  pktdrv_rx_pending( void );

#endif
