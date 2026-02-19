#include "pktdrv.h"

unsigned char  rxBuf[RX_BUF_SIZE];
volatile unsigned int  rxLen = 0;
volatile unsigned char rxReady = 0;
unsigned char  localMac[6];

static int handleIp  = -1;
static int handleArp = -1;

static int pktdrv_access( unsigned int ethertype )
{
    union REGS r;
    struct SREGS sr;
    static unsigned char typebuf[2];

    typebuf[0] = (unsigned char)( ethertype >> 8 );
    typebuf[1] = (unsigned char)( ethertype & 0xFF );

    memset( &r, 0, sizeof( r ) );
    r.h.ah = 0x02;
    r.h.al = 0x01;              /* DIX Ethernet */
    r.x.bx = 0xFFFF;            /* any interface */
    r.x.dx = 0;                 /* any type */
    r.x.cx = 2;                 /* typelen */
    segread( &sr );
    sr.ds = FP_SEG( (void far *)typebuf );
    r.x.si = FP_OFF( (void far *)typebuf );
    sr.es = FP_SEG( (void ( __far * )())pktcb_upcall );
    r.x.di = FP_OFF( (void ( __far * )())pktcb_upcall );

    int86x( PKT_INT, &r, &r, &sr );

    if ( r.x.cflag ) return -1;
    return r.x.ax;
}

static int pktdrv_release( int handle )
{
    union REGS r;
    r.h.ah = 0x03;
    r.x.bx = handle;
    int86( PKT_INT, &r, &r );
    return r.x.cflag ? -1 : 0;
}

static int pktdrv_getaddr( int handle, unsigned char *mac )
{
    union REGS r;
    struct SREGS sr;
    r.h.ah = 0x06;
    r.x.bx = handle;
    r.x.cx = 6;
    segread( &sr );
    sr.es = FP_SEG( (void far *)mac );
    r.x.di = FP_OFF( (void far *)mac );
    int86x( PKT_INT, &r, &r, &sr );
    return r.x.cflag ? -1 : 0;
}

int pktdrv_init( void )
{
    rxLen = 0;
    rxReady = 0;
    memset( rxBuf, 0, RX_BUF_SIZE );

    /* Save DS for the ASM callback */
    pktcb_setds();

    /* Register for IP (0x0800) */
    handleIp = pktdrv_access( 0x0800 );
    if ( handleIp < 0 ) return -1;

    /* Register for ARP (0x0806) */
    handleArp = pktdrv_access( 0x0806 );
    if ( handleArp < 0 ) {
        pktdrv_release( handleIp );
        handleIp = -1;
        return -1;
    }

    if ( pktdrv_getaddr( handleIp, localMac ) < 0 ) {
        memset( localMac, 0, 6 );
    }

    return 0;
}

void pktdrv_shutdown( void )
{
    if ( handleIp >= 0 ) {
        pktdrv_release( handleIp );
        handleIp = -1;
    }
    if ( handleArp >= 0 ) {
        pktdrv_release( handleArp );
        handleArp = -1;
    }
}

int pktdrv_send( const void far *buf, unsigned int len )
{
    union REGS r;
    struct SREGS sr;

    r.h.ah = 0x04;
    segread( &sr );
    sr.ds = FP_SEG( buf );
    r.x.si = FP_OFF( buf );
    r.x.cx = len;
    int86x( PKT_INT, &r, &r, &sr );

    return r.x.cflag ? -1 : 0;
}

int pktdrv_rx_pending( void )
{
    return rxReady;
}
