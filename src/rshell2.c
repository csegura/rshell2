/*
   RSHELL2 - Remote Shell over minimal UDP (no mTCP)
   (c) 2024 by romheat, licensed under MIT
   
   TSR mode: installs ISR hooks, returns to DOS prompt.
   Commands execute via keystroke injection into COMMAND.COM.
*/

#include <dos.h>
#include <io.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <direct.h>
#include <ctype.h>
#include <i86.h>

#include "pktdrv.h"
#include "miniudp.h"
#include "protocol.h"

/* TSR signature for /U unload detection */
typedef struct {
    char     sig[8];
    uint16_t mySegment;
    void ( __interrupt __far *savedInt1C )();
    void ( __interrupt __far *savedInt28 )();
    void ( far *pfnShutdown )( void );
} TsrSignature;

static TsrSignature tsrSig = { "RSH2v2" };

static volatile int wantUnload = 0;

#define CMD_BUF_SIZE   256
#define FILE_READ_SIZE MAX_PAYLOAD
#define CMDOUT_FILE    "C:\\CMDOUT.TMP"
#define CMDDONE_FILE   "C:\\RSHDONE.TMP"
#define CMDBAT_FILE    "C:\\RSHCMD.BAT"
#define LOG_FILE       "C:\\RSHELL2.LOG"
#define ISR_TICK_DIV   3

static uint8_t  hostIp[4] = { 10, 0, 2, 2 };
static uint16_t hostPort = 0;
static uint8_t  txSeq = 0;
static int      connected = 0;

static char pendingCmd[CMD_BUF_SIZE];
static volatile int hasPendingCmd = 0;
static volatile int cmdRunning = 0;
static volatile uint16_t cmdTimeout = 0;
#define CMD_TIMEOUT_TICKS  3600  /* ~200 seconds at 18.2 Hz */

static char cwd[128];
static char cwdDrive;

static FILE *uploadFile = NULL;
static volatile int uploadActive = 0;
static unsigned long uploadBytes = 0;

static uint8_t txBuf[PKT_HDR_SIZE + MAX_PAYLOAD];

/* ISR infrastructure */
static uint8_t far *indos_ptr = NULL;
static uint8_t far *crite_ptr = NULL;
static uint16_t myPsp = 0;
static uint8_t isrStack[4096];

static volatile int isrBusy = 0;
static volatile int isrDeferred = 0;
static volatile uint8_t tickCounter = 0;

static void ( __interrupt __far *oldTimerHandler )( );
static void ( __interrupt __far *oldIdleHandler )( );

/* Forward declarations for ISR handlers (needed by handleUnload) */
static void __interrupt __far myTimerHandler( );
static void __interrupt __far myIdleHandler( );

/* Static vars for ISR stack switch */
static uint16_t svcSavedSS, svcSavedSP;
static uint16_t svcNewSS, svcNewSP;
static uint16_t svcSavedPsp;
static void far *svcSavedDta;

/* ISR tx buffer (separate from main tx buffer) */
static uint8_t isrTxBuf[PKT_HDR_SIZE + MAX_PAYLOAD];


/* --- DTA helpers --- */

static void far *getDta( void )
{
    union REGS r;
    struct SREGS sr;
    r.h.ah = 0x2F;
    intdosx( &r, &r, &sr );
    return MK_FP( sr.es, r.x.bx );
}

static void setDta( void far *dta )
{
    union REGS r;
    struct SREGS sr;
    r.h.ah = 0x1A;
    r.x.dx = FP_OFF( dta );
    sr.ds = FP_SEG( dta );
    intdosx( &r, &r, &sr );
}


/* --- Helpers --- */

static void updateCwd( void )
{
    unsigned driveNum;
    _dos_getdrive( &driveNum );
    cwdDrive = 'A' + driveNum - 1;
    getcwd( cwd, sizeof( cwd ) );
}

static void logMsg( const char *msg )
{
    FILE *f = fopen( LOG_FILE, "a" );
    if ( f != NULL ) {
        fprintf( f, "%s\n", msg );
        fclose( f );
    }
}

static void getDosPointers( void )
{
    union REGS r;
    struct SREGS sr;
    r.h.ah = 0x34;
    intdosx( &r, &r, &sr );
    indos_ptr = (uint8_t far *)MK_FP( sr.es, r.x.bx );
    crite_ptr = indos_ptr - 1;
}

static uint16_t getPsp( void )
{
    union REGS r;
    r.h.ah = 0x51;
    intdos( &r, &r );
    return r.x.bx;
}

static void setPsp( uint16_t psp )
{
    union REGS r;
    r.h.ah = 0x50;
    r.x.bx = psp;
    intdos( &r, &r );
}

static int fileExists( const char *path )
{
    int fd = open( path, O_RDONLY );
    if ( fd >= 0 ) {
        close( fd );
        return 1;
    }
    return 0;
}


/* --- Key queue (lock-free SPSC ring buffer for ISR->stuffKey) --- */

#define KEY_QUEUE_SIZE 32

static volatile uint8_t kqAscii[KEY_QUEUE_SIZE];
static volatile uint8_t kqScan[KEY_QUEUE_SIZE];
static volatile uint8_t kqHead = 0, kqTail = 0;

static void kqEnqueue( uint8_t ascii, uint8_t scancode )
{
    uint8_t next = ( kqHead + 1 ) % KEY_QUEUE_SIZE;
    if ( next != kqTail ) {
        kqAscii[kqHead] = ascii;
        kqScan[kqHead] = scancode;
        kqHead = next;
    }
}

static int kqDequeue( uint8_t *ascii, uint8_t *scancode )
{
    if ( kqTail == kqHead ) return 0;
    *ascii = kqAscii[kqTail];
    *scancode = kqScan[kqTail];
    kqTail = ( kqTail + 1 ) % KEY_QUEUE_SIZE;
    return 1;
}


/* --- Keyboard injection --- */

static void stuffKey( uint8_t ascii, uint8_t scancode )
{
    uint8_t a = ascii, s = scancode;
    _asm {
        mov ah, 05h
        mov ch, s
        mov cl, a
        int 16h
    }
}

static void stuffString( const char *s )
{
    while ( *s ) {
        stuffKey( (uint8_t)*s, 0 );
        s++;
    }
}


/* --- Packet send --- */

static void sendPacket( uint8_t type, const void *payload, uint16_t len )
{
    PktHdr *hdr;
    if ( hostPort == 0 ) return;
    if ( len > MAX_PAYLOAD ) len = MAX_PAYLOAD;

    hdr = (PktHdr *)txBuf;
    hdr->type = type;
    hdr->seq  = txSeq++;
    hdr->len  = len;

    if ( payload != NULL && len > 0 ) {
        memcpy( txBuf + PKT_HDR_SIZE, payload, len );
    }

    miniudp_send( hostIp, RSHELL2_PORT, hostPort,
                  txBuf, PKT_HDR_SIZE + len );
}

static void isrSendPacket( uint8_t type, const void *payload, uint16_t len )
{
    PktHdr *hdr;
    if ( hostPort == 0 ) return;
    if ( len > MAX_PAYLOAD ) len = MAX_PAYLOAD;

    hdr = (PktHdr *)isrTxBuf;
    hdr->type = type;
    hdr->seq  = txSeq++;
    hdr->len  = len;

    if ( payload != NULL && len > 0 ) {
        memcpy( isrTxBuf + PKT_HDR_SIZE, payload, len );
    }

    miniudp_send( hostIp, RSHELL2_PORT, hostPort,
                  isrTxBuf, PKT_HDR_SIZE + len );
}

static void sendCmdDone( uint16_t exitcode )
{
    CmdDone done;
    done.exitcode = exitcode;
    sendPacket( PKT_CMD_DONE, &done, sizeof( done ) );
}

static void drainRx( void )
{
    UdpRxInfo info;
    while ( miniudp_process( &info ) ) {
        miniudp_rx_consume();
    }
}

static void sendCmdOut( const char *buf, uint16_t len )
{
    while ( len > 0 ) {
        uint16_t chunk = len;
        if ( chunk > MAX_PAYLOAD ) chunk = MAX_PAYLOAD;
        sendPacket( PKT_CMD_OUT, buf, chunk );
        buf += chunk;
        len -= chunk;
        drainRx();
    }
}

static void sendString( const char *s )
{
    sendCmdOut( s, strlen( s ) );
}

static void sendFileAsOutput( const char *filename )
{
    int fd = open( filename, O_RDONLY | O_BINARY );
    char buf[FILE_READ_SIZE];
    int n;
    if ( fd < 0 ) return;
    while ( ( n = read( fd, buf, FILE_READ_SIZE ) ) > 0 ) {
        sendCmdOut( buf, n );
    }
    close( fd );
}


/* --- ISR service: drain rx for ARP/PING/HELLO/CMD --- */

static void isrDrainRx( void )
{
    UdpRxInfo info;
    while ( miniudp_process( &info ) ) {
        if ( info.dstport == RSHELL2_PORT && info.paylen >= PKT_HDR_SIZE ) {
            PktHdr *hdr = (PktHdr *)info.payload;
            const uint8_t *payload = info.payload + PKT_HDR_SIZE;

            switch ( hdr->type ) {
            case PKT_PING:
                isrSendPacket( PKT_PONG, NULL, 0 );
                break;

            case PKT_HELLO:
                memcpy( hostIp, info.srcip, 4 );
                hostPort = info.srcport;
                connected = 1;
                if ( uploadActive ) {
                    if ( uploadFile != NULL ) {
                        fclose( uploadFile );
                        uploadFile = NULL;
                    }
                    uploadActive = 0;
                }
                hasPendingCmd = 0;
                cmdRunning = 0;
                {
                    char wbuf[16];
                    strcpy( wbuf, "RSHELL2" );
                    isrSendPacket( PKT_WELCOME, wbuf, 8 );
                }
                break;

            case PKT_CMD:
                if ( !hasPendingCmd && !cmdRunning && !uploadActive &&
                     hdr->len > 0 && hdr->len < CMD_BUF_SIZE ) {
                    memcpy( pendingCmd, payload, hdr->len );
                    pendingCmd[hdr->len] = '\0';
                    hasPendingCmd = 1;
                }
                break;

            case PKT_KEY:
                if ( hdr->len >= 2 ) {
                    kqEnqueue( payload[0], payload[1] );
                }
                break;

            case PKT_FILE_DATA:
                if ( uploadActive && uploadFile != NULL && hdr->len > 0 ) {
                    fwrite( payload, 1, hdr->len, uploadFile );
                    uploadBytes += hdr->len;
                }
                break;

            case PKT_FILE_END:
                if ( uploadActive && uploadFile != NULL ) {
                    fclose( uploadFile );
                    uploadFile = NULL;
                    uploadActive = 0;
                    {
                        char msg[64];
                        CmdDone done;
                        sprintf( msg, "Uploaded %lu bytes\r\n", uploadBytes );
                        isrSendPacket( PKT_CMD_OUT, msg, strlen( msg ) );
                        done.exitcode = 0;
                        isrSendPacket( PKT_CMD_DONE, &done, sizeof( done ) );
                    }
                }
                break;
            }
        }
        miniudp_rx_consume();
    }
}

static void isrService( void )
{
    if ( isrBusy ) {
        isrDeferred = 1;
        return;
    }
    isrBusy = 1;

    svcNewSS = FP_SEG( (void far *)isrStack );
    svcNewSP = FP_OFF( (void far *)isrStack ) + sizeof( isrStack ) - 2;

    _asm {
        cli
        mov word ptr svcSavedSS, ss
        mov word ptr svcSavedSP, sp
        mov ss, word ptr svcNewSS
        mov sp, word ptr svcNewSP
        sti
    }

    svcSavedPsp = getPsp();
    setPsp( myPsp );

    isrDrainRx();

    {
        uint8_t ka, ks;
        while ( kqDequeue( &ka, &ks ) ) {
            stuffKey( ka, ks );
        }
    }

    setPsp( svcSavedPsp );

    _asm {
        cli
        mov ss, word ptr svcSavedSS
        mov sp, word ptr svcSavedSP
        sti
    }

    isrBusy = 0;
    isrDeferred = 0;
}


/* --- Builtins (safe from INT 28h — file I/O only, no EXEC) --- */

static int handleCd( char *arg )
{
    char msg[160];
    while ( *arg == ' ' ) arg++;

    if ( *arg == '\0' ) {
        sprintf( msg, "%s\r\n", cwd );
        sendString( msg );
        return 1;
    }

    if ( arg[1] == ':' ) {
        unsigned newDrive = toupper( arg[0] ) - 'A' + 1;
        _dos_setdrive( newDrive, NULL );
    }

    if ( chdir( arg ) != 0 ) {
        sprintf( msg, "Directory not found: %s\r\n", arg );
        sendString( msg );
        return 1;
    }

    updateCwd();
    sprintf( msg, "%s\r\n", cwd );
    sendString( msg );
    return 1;
}

static int handleDriveChange( char *cmd )
{
    if ( strlen( cmd ) == 2 && cmd[1] == ':' && isalpha( cmd[0] ) ) {
        unsigned total;
        unsigned newDrive = toupper( cmd[0] ) - 'A' + 1;
        char msg[140];
        _dos_setdrive( newDrive, &total );
        chdir( "\\" );
        updateCwd();
        sprintf( msg, "%s\r\n", cwd );
        sendString( msg );
        return 1;
    }
    return 0;
}

static int handleCat( char *arg )
{
    int fd;
    char buf[FILE_READ_SIZE];
    int n;

    while ( *arg == ' ' ) arg++;
    if ( *arg == '\0' ) {
        sendString( "Usage: !cat <filename>\r\n" );
        return 1;
    }

    fd = open( arg, O_RDONLY | O_BINARY );
    if ( fd < 0 ) {
        char msg[160];
        sprintf( msg, "Cannot open: %s\r\n", arg );
        sendString( msg );
        return 1;
    }

    while ( ( n = read( fd, buf, FILE_READ_SIZE ) ) > 0 ) {
        sendCmdOut( buf, n );
    }
    close( fd );
    sendString( "\r\n" );
    return 1;
}

static int handleDel( char *arg )
{
    char msg[160];
    while ( *arg == ' ' ) arg++;
    if ( *arg == '\0' ) {
        sendString( "Usage: !del <file>\r\n" );
        return 1;
    }
    if ( remove( arg ) == 0 ) {
        sprintf( msg, "Deleted %s\r\n", arg );
    } else {
        sprintf( msg, "Cannot delete: %s\r\n", arg );
    }
    sendString( msg );
    return 1;
}

static int handleGet( char *arg )
{
    int fd;
    char buf[FILE_READ_SIZE];
    char msg[80];
    CmdDone done;
    int n;
    unsigned long total = 0;

    while ( *arg == ' ' ) arg++;
    if ( *arg == '\0' ) {
        sendString( "Usage: !get <filename>\r\n" );
        return 1;
    }

    fd = open( arg, O_RDONLY | O_BINARY );
    if ( fd < 0 ) {
        sprintf( msg, "Cannot open: %s\r\n", arg );
        sendString( msg );
        return 1;
    }

    while ( ( n = read( fd, buf, FILE_READ_SIZE ) ) > 0 ) {
        sendPacket( PKT_FILE_DATA, buf, n );
        total += n;
    }
    close( fd );

    sendPacket( PKT_FILE_END, NULL, 0 );

    sprintf( msg, "Sent %lu bytes\r\n", total );
    sendString( msg );
    done.exitcode = 0;
    sendPacket( PKT_CMD_DONE, &done, sizeof( done ) );
    return 2;
}

static int handlePut( char *arg )
{
    while ( *arg == ' ' ) arg++;
    if ( *arg == '\0' ) {
        sendString( "Usage: !put <remote_path>\r\n" );
        return 1;
    }

    if ( uploadActive ) {
        sendString( "Upload already in progress\r\n" );
        return 1;
    }

    uploadFile = fopen( arg, "wb" );
    if ( uploadFile == NULL ) {
        char msg[160];
        sprintf( msg, "Cannot create: %s\r\n", arg );
        sendString( msg );
        return 1;
    }

    uploadBytes = 0;
    uploadActive = 1;
    sendString( "READY\r\n" );
    return 2;
}

static int handleScreen( void )
{
    uint8_t far *vram = (uint8_t far *)MK_FP( 0xB800, 0 );
    static uint8_t scrbuf[4000];
    char msg[40];
    CmdDone done;
    uint16_t off = 0;

    _fmemcpy( scrbuf, vram, 4000 );

    while ( off < 4000 ) {
        uint16_t chunk = 4000 - off;
        if ( chunk > MAX_PAYLOAD ) chunk = MAX_PAYLOAD;
        sendPacket( PKT_FILE_DATA, scrbuf + off, chunk );
        off += chunk;
    }

    sendPacket( PKT_FILE_END, NULL, 0 );

    sprintf( msg, "Sent 4000 bytes\r\n" );
    sendString( msg );
    done.exitcode = 0;
    sendPacket( PKT_CMD_DONE, &done, sizeof( done ) );
    return 2;
}

static int handleUnload( void )
{
    void ( __interrupt __far *cur1C )();
    void ( __interrupt __far *cur28 )();

    cur1C = _dos_getvect( 0x1C );
    cur28 = _dos_getvect( 0x28 );

    if ( FP_SEG( cur1C ) != FP_SEG( myTimerHandler ) ||
         FP_SEG( cur28 ) != FP_SEG( myIdleHandler ) ) {
        sendString( "Cannot unload: another TSR hooked after RSHELL2\r\n" );
        return 1;
    }

    sendString( "RSHELL2 shutting down network...\r\n" );
    sendCmdDone( 0 );
    wantUnload = 1;
    return 2;
}

static int handleHelp( void )
{
    sendString( "RSHELL2 built-in commands:\r\n" );
    sendString( "  CD <path>         Change directory\r\n" );
    sendString( "  D:                Change drive\r\n" );
    sendString( "  !cat <file>       Show file contents\r\n" );
    sendString( "  !del <file>       Delete file\r\n" );
    sendString( "  !get <file>       Download file to host\r\n" );
    sendString( "  !put <file>       Upload file from host\r\n" );
    sendString( "  !screen           Capture screen VRAM to host\r\n" );
    sendString( "  !key (client)     Send keystrokes to DOS\r\n" );
    sendString( "  !unload           Shutdown network (then /U to free)\r\n" );
    sendString( "  !help             This help\r\n" );
    sendString( "  exit / quit       Disconnect\r\n" );
    return 1;
}

static int processBuiltin( char *cmd )
{
    if ( handleDriveChange( cmd ) ) return 1;
    if ( strnicmp( cmd, "CD ", 3 ) == 0 ) return handleCd( cmd + 3 );
    if ( strnicmp( cmd, "CD\\", 3 ) == 0 ) return handleCd( cmd + 2 );
    if ( stricmp( cmd, "CD" ) == 0 ) return handleCd( cmd + 2 );
    if ( strnicmp( cmd, "!cat ", 5 ) == 0 ) return handleCat( cmd + 5 );
    if ( strnicmp( cmd, "!del ", 5 ) == 0 ) return handleDel( cmd + 5 );
    if ( strnicmp( cmd, "!get ", 5 ) == 0 ) return handleGet( cmd + 5 );
    if ( strnicmp( cmd, "!put ", 5 ) == 0 ) return handlePut( cmd + 5 );
    if ( stricmp( cmd, "!screen" ) == 0 ) return handleScreen();
    if ( stricmp( cmd, "!unload" ) == 0 ) return handleUnload();
    if ( stricmp( cmd, "!help" ) == 0 ) return handleHelp();
    return 0;
}


/* --- Command launch via keystroke injection --- */

static void launchCommand( void )
{
    char *cmd = pendingCmd;

    while ( *cmd == ' ' ) cmd++;
    if ( *cmd == '\0' ) {
        sendCmdDone( 0 );
        hasPendingCmd = 0;
        return;
    }

    if ( stricmp( cmd, "exit" ) == 0 || stricmp( cmd, "quit" ) == 0 ) {
        sendString( "Bye.\r\n" );
        sendCmdDone( 0 );
        connected = 0;
        hostPort = 0;
        hasPendingCmd = 0;
        return;
    }

    {
        int rc = processBuiltin( cmd );
        if ( rc == 1 ) {
            sendCmdDone( 0 );
            updateCwd();
            hasPendingCmd = 0;
            return;
        }
        if ( rc == 2 ) {
            hasPendingCmd = 0;
            return;
        }
    }

    logMsg( cmd );

    /* Write BAT file using fopen (proven to work from INT 28h via logMsg) */
    {
        FILE *f = fopen( CMDBAT_FILE, "wb" );
        if ( f == NULL ) {
            sendString( "ERROR: Cannot create RSHCMD.BAT\r\n" );
            sendCmdDone( 1 );
            hasPendingCmd = 0;
            return;
        }
        fprintf( f, "@ECHO OFF\r\n" );
        fprintf( f, "COMMAND /C %s > %s\r\n", cmd, CMDOUT_FILE );
        fprintf( f, "@ECHO DONE > %s\r\n", CMDDONE_FILE );
        fclose( f );
    }

    /* Remove stale marker */
    remove( CMDDONE_FILE );
    remove( CMDOUT_FILE );

    /* Stuff full path into keyboard buffer (CD may have changed CDS) */
    stuffString( "C:\\RSHCMD\r" );

    hasPendingCmd = 0;
    cmdTimeout = 0;
    cmdRunning = 1;
}


/* --- Collect command output (called when done marker exists) --- */

static void collectOutput( void )
{
    sendFileAsOutput( CMDOUT_FILE );
    remove( CMDOUT_FILE );
    remove( CMDDONE_FILE );
    remove( CMDBAT_FILE );
    sendCmdDone( 0 );
    updateCwd();
    cmdRunning = 0;
}


/* --- ISR INT 28h work: launch commands or collect output --- */

static void isrIdleWork( void )
{
    if ( isrBusy ) return;
    isrBusy = 1;

    svcNewSS = FP_SEG( (void far *)isrStack );
    svcNewSP = FP_OFF( (void far *)isrStack ) + sizeof( isrStack ) - 2;

    _asm {
        cli
        mov word ptr svcSavedSS, ss
        mov word ptr svcSavedSP, sp
        mov ss, word ptr svcNewSS
        mov sp, word ptr svcNewSP
        sti
    }

    svcSavedPsp = getPsp();
    svcSavedDta = getDta();
    setPsp( myPsp );

    if ( hasPendingCmd ) {
        launchCommand();
    } else if ( cmdRunning ) {
        if ( fileExists( CMDDONE_FILE ) ) {
            collectOutput();
        } else if ( cmdTimeout >= CMD_TIMEOUT_TICKS ) {
            sendString( "ERROR: Command timed out\r\n" );
            sendCmdDone( 1 );
            remove( CMDBAT_FILE );
            remove( CMDOUT_FILE );
            remove( CMDDONE_FILE );
            cmdRunning = 0;
        }
    }

    setPsp( svcSavedPsp );
    setDta( svcSavedDta );

    _asm {
        cli
        mov ss, word ptr svcSavedSS
        mov sp, word ptr svcSavedSP
        sti
    }

    isrBusy = 0;
}


/* --- Timer ISR (INT 1Ch, 18.2 Hz) --- */

static void __interrupt __far myTimerHandler( )
{
    tickCounter++;
    if ( cmdRunning ) cmdTimeout++;

    if ( tickCounter % ISR_TICK_DIV == 0 ) {
        if ( *indos_ptr == 0 && *crite_ptr == 0 ) {
            isrService();
        } else {
            isrDeferred = 1;
        }
    }

    _chain_intr( oldTimerHandler );
}


/* --- Idle ISR (INT 28h) --- */

static void __interrupt __far myIdleHandler( )
{
    if ( wantUnload ) {
        pktdrv_shutdown();
        _disable();
        _dos_setvect( 0x1C, oldTimerHandler );
        _dos_setvect( 0x28, oldIdleHandler );
        _enable();
        connected = 0;
        hostPort = 0;
        wantUnload = 0;
        return;
    }

    if ( ( hasPendingCmd || cmdRunning ) &&
         *indos_ptr <= 1 && *crite_ptr == 0 ) {
        isrIdleWork();
    } else if ( isrDeferred || uploadActive ) {
        isrService();
    }

    _chain_intr( oldIdleHandler );
}


static void installHooks( void )
{
    tickCounter = 0;
    isrBusy = 0;
    isrDeferred = 0;

    _disable();
    oldTimerHandler = _dos_getvect( 0x1C );
    _dos_setvect( 0x1C, myTimerHandler );
    oldIdleHandler = _dos_getvect( 0x28 );
    _dos_setvect( 0x28, myIdleHandler );
    _enable();
}


/* --- ARP resolve gateway --- */

static int resolveGateway( void )
{
    int attempts;
    uint32_t far *timer = (uint32_t far *)MK_FP( 0x40, 0x6C );
    UdpRxInfo info;

    printf( "Resolving gateway MAC for %d.%d.%d.%d...\n",
            gwIp[0], gwIp[1], gwIp[2], gwIp[3] );

    for ( attempts = 0; attempts < 20; attempts++ ) {
        uint32_t start;
        int ticks;

        miniudp_arp_request( gwIp );

        start = *timer;
        for ( ticks = 0; ticks < 18; ticks++ ) {
            while ( *timer == start + ticks ) {
                if ( miniudp_process( &info ) ) {
                    miniudp_rx_consume();
                }
                if ( gwMacResolved ) {
                    printf( "Gateway MAC: %02X:%02X:%02X:%02X:%02X:%02X\n",
                            gwMac[0], gwMac[1], gwMac[2],
                            gwMac[3], gwMac[4], gwMac[5] );
                    return 0;
                }
            }
        }
    }
    return -1;
}


/* --- Command-line unload (/U) --- */

static int doUnload( void )
{
    union REGS r;
    struct SREGS sr;
    uint16_t far *listOfLists;
    uint16_t firstMcb;
    uint16_t mcbSeg;
    TsrSignature far *found = NULL;
    void ( __interrupt __far *cur1C )();
    void ( __interrupt __far *cur28 )();

    printf( "Searching for resident RSHELL2...\n" );

    /* Get List of Lists (INT 21h AH=52h) */
    r.h.ah = 0x52;
    intdosx( &r, &r, &sr );
    listOfLists = (uint16_t far *)MK_FP( sr.es, r.x.bx );
    firstMcb = *( (uint16_t far *)MK_FP( sr.es, r.x.bx - 2 ) );

    /* Walk MCB chain looking for signature */
    mcbSeg = firstMcb;
    while ( 1 ) {
        uint8_t far *mcb = (uint8_t far *)MK_FP( mcbSeg, 0 );
        uint16_t blockSeg = mcbSeg + 1;
        uint16_t blockSize = *( (uint16_t far *)MK_FP( mcbSeg, 3 ) );
        unsigned long blockBytes = (unsigned long)blockSize << 4;
        unsigned long offset;

        for ( offset = 0; offset + sizeof( TsrSignature ) <= blockBytes;
              offset += 16 ) {
            TsrSignature far *p = (TsrSignature far *)MK_FP( blockSeg,
                                                              (uint16_t)offset );
            if ( _fmemcmp( p->sig, "RSH2v2", 6 ) == 0 ) {
                found = p;
                break;
            }
        }
        if ( found != NULL ) break;

        if ( *mcb == 'Z' ) break;  /* last MCB */
        mcbSeg += blockSize + 1;
    }

    if ( found == NULL ) {
        printf( "RSHELL2 is not resident.\n" );
        return 1;
    }

    printf( "Found resident copy at segment %04X\n", found->mySegment );

    /* Check that INT vectors still point to resident segment */
    cur1C = _dos_getvect( 0x1C );
    cur28 = _dos_getvect( 0x28 );

    if ( FP_SEG( cur1C ) != found->mySegment ||
         FP_SEG( cur28 ) != found->mySegment ) {
        printf( "Cannot unload: another TSR has hooked INT 1Ch or 28h.\n" );
        printf( "  INT 1Ch -> %04X:%04X (expected seg %04X)\n",
                FP_SEG( cur1C ), FP_OFF( cur1C ), found->mySegment );
        printf( "  INT 28h -> %04X:%04X (expected seg %04X)\n",
                FP_SEG( cur28 ), FP_OFF( cur28 ), found->mySegment );
        return 1;
    }

    /* Shutdown packet driver via function pointer */
    if ( found->pfnShutdown != NULL ) {
        found->pfnShutdown();
    }

    /* Restore original vectors */
    _disable();
    _dos_setvect( 0x1C, found->savedInt1C );
    _dos_setvect( 0x28, found->savedInt28 );
    _enable();

    /* Free environment block */
    {
        uint16_t far *envSeg = (uint16_t far *)MK_FP( found->mySegment, 0x2C );
        if ( *envSeg != 0 ) {
            r.h.ah = 0x49;
            sr.es = *envSeg;
            intdosx( &r, &r, &sr );
        }
    }

    /* Free TSR memory block */
    r.h.ah = 0x49;
    sr.es = found->mySegment;
    intdosx( &r, &r, &sr );

    printf( "RSHELL2 unloaded successfully.\n" );
    return 0;
}


/* --- Main --- */

int main( int argc, char *argv[] )
{
    unsigned residentParas;

    if ( argc > 1 && ( stricmp( argv[1], "/U" ) == 0 ||
                       stricmp( argv[1], "-u" ) == 0 ) ) {
        return doUnload();
    }

    printf( "RSHELL2 - Remote Shell (minimal UDP, no mTCP)\n" );
    printf( "Listening on UDP port %u\n\n", RSHELL2_PORT );

    if ( pktdrv_init() != 0 ) {
        printf( "ERROR: Cannot init packet driver on INT 0x%02X\n", PKT_INT );
        printf( "Make sure NE2000.COM is loaded first.\n" );
        return 1;
    }

    printf( "Local MAC: %02X:%02X:%02X:%02X:%02X:%02X\n",
            localMac[0], localMac[1], localMac[2],
            localMac[3], localMac[4], localMac[5] );

    miniudp_init();

    if ( resolveGateway() != 0 ) {
        printf( "WARNING: Could not resolve gateway. Continuing anyway.\n" );
    }

    getDosPointers();
    myPsp = getPsp();
    printf( "InDOS@%Fp CritErr@%Fp PSP=%04X\n", indos_ptr, crite_ptr, myPsp );

    updateCwd();
    logMsg( "START" );

    installHooks();

    /* Populate TSR signature for /U unload detection */
    tsrSig.mySegment = myPsp;
    tsrSig.savedInt1C = oldTimerHandler;
    tsrSig.savedInt28 = oldIdleHandler;
    tsrSig.pfnShutdown = (void ( far * )( void ))pktdrv_shutdown;

    printf( "RSHELL2 resident. Listening on UDP %u.\n", RSHELL2_PORT );
    printf( "Run RSHELL2 /U to unload.\n" );

    {
        uint16_t far *mcbSize = (uint16_t far *)MK_FP( myPsp - 1, 3 );
        residentParas = *mcbSize;
    }

    printf( "Resident size: %u paragraphs (%luK)\n",
            residentParas, (unsigned long)residentParas * 16 / 1024 );

    _dos_keep( 0, residentParas );

    return 0;
}
