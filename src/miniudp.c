#include "miniudp.h"
#include "pktdrv.h"

uint8_t myIp[4]  = { 10, 0, 2, 15 };
uint8_t gwIp[4]  = { 10, 0, 2, 2 };
uint8_t gwMac[6] = { 0, 0, 0, 0, 0, 0 };
int     gwMacResolved = 0;

static uint16_t ipId = 1;

static uint8_t txFrame[1514];

static const uint8_t bcastMac[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

uint16_t ip_checksum( const void *data, int len )
{
    const uint16_t *p = (const uint16_t *)data;
    uint32_t sum = 0;
    while ( len > 1 ) {
        sum += *p++;
        len -= 2;
    }
    if ( len == 1 ) {
        sum += *(const uint8_t *)p;
    }
    while ( sum >> 16 ) {
        sum = ( sum & 0xFFFF ) + ( sum >> 16 );
    }
    return (uint16_t)( ~sum );
}

void miniudp_init( void )
{
    gwMacResolved = 0;
}

static void handle_arp( const uint8_t *frame, uint16_t len )
{
    const ArpPkt *arp;

    if ( len < ETH_HDR_SIZE + (uint16_t)sizeof( ArpPkt ) ) return;
    arp = (const ArpPkt *)( frame + ETH_HDR_SIZE );

    if ( ntohs( arp->hw_type ) != 1 ) return;
    if ( ntohs( arp->proto_type ) != 0x0800 ) return;

    if ( ntohs( arp->oper ) == 2 ) {
        if ( memcmp( arp->sender_ip, gwIp, 4 ) == 0 ) {
            memcpy( gwMac, arp->sender_mac, 6 );
            gwMacResolved = 1;
        }
    }

    if ( ntohs( arp->oper ) == 1 ) {
        if ( memcmp( arp->target_ip, myIp, 4 ) == 0 ) {
            uint8_t reply[ETH_HDR_SIZE + sizeof( ArpPkt )];
            EthHdr *reth = (EthHdr *)reply;
            ArpPkt *rarp = (ArpPkt *)( reply + ETH_HDR_SIZE );

            memcpy( reth->dst, arp->sender_mac, 6 );
            memcpy( reth->src, localMac, 6 );
            reth->type = htons( ETH_TYPE_ARP );

            rarp->hw_type    = htons( 1 );
            rarp->proto_type = htons( 0x0800 );
            rarp->hw_len     = 6;
            rarp->proto_len  = 4;
            rarp->oper       = htons( 2 );
            memcpy( rarp->sender_mac, localMac, 6 );
            memcpy( rarp->sender_ip, myIp, 4 );
            memcpy( rarp->target_mac, arp->sender_mac, 6 );
            memcpy( rarp->target_ip, arp->sender_ip, 4 );

            pktdrv_send( (const void far *)reply,
                         ETH_HDR_SIZE + sizeof( ArpPkt ) );
        }
    }
}

void miniudp_arp_request( const uint8_t *targetip )
{
    uint8_t pkt[ETH_HDR_SIZE + sizeof( ArpPkt )];
    EthHdr *eth = (EthHdr *)pkt;
    ArpPkt *arp = (ArpPkt *)( pkt + ETH_HDR_SIZE );

    memcpy( eth->dst, bcastMac, 6 );
    memcpy( eth->src, localMac, 6 );
    eth->type = htons( ETH_TYPE_ARP );

    arp->hw_type    = htons( 1 );
    arp->proto_type = htons( 0x0800 );
    arp->hw_len     = 6;
    arp->proto_len  = 4;
    arp->oper       = htons( 1 );
    memcpy( arp->sender_mac, localMac, 6 );
    memcpy( arp->sender_ip, myIp, 4 );
    memset( arp->target_mac, 0, 6 );
    memcpy( arp->target_ip, targetip, 4 );

    pktdrv_send( (const void far *)pkt,
                 ETH_HDR_SIZE + sizeof( ArpPkt ) );
}

int miniudp_process( UdpRxInfo *info )
{
    const uint8_t *frame;
    const EthHdr *eth;
    const IpHdr  *ip;
    const UdpHdr *udp;
    uint16_t ethtype, udplen, pktlen;

    if ( !rxReady ) return 0;

    frame = rxBuf;
    pktlen = rxLen;

    if ( pktlen < ETH_HDR_SIZE ) goto consume;

    eth = (const EthHdr *)frame;
    ethtype = ntohs( eth->type );

    if ( ethtype == ETH_TYPE_ARP ) {
        handle_arp( frame, pktlen );
        goto consume;
    }

    if ( ethtype != ETH_TYPE_IP ) goto consume;
    if ( pktlen < ETH_HDR_SIZE + IP_HDR_SIZE ) goto consume;

    ip = (const IpHdr *)( frame + ETH_HDR_SIZE );
    if ( ip->proto != IP_PROTO_UDP ) goto consume;
    if ( memcmp( ip->dstip, myIp, 4 ) != 0 ) goto consume;
    if ( pktlen < ALL_HDR_SIZE ) goto consume;

    udp = (const UdpHdr *)( frame + ETH_HDR_SIZE + IP_HDR_SIZE );
    udplen = ntohs( udp->len );
    if ( udplen < UDP_HDR_SIZE ) goto consume;

    memcpy( info->srcip, ip->srcip, 4 );
    info->srcport = ntohs( udp->srcport );
    info->dstport = ntohs( udp->dstport );
    info->payload = frame + ALL_HDR_SIZE;
    info->paylen  = udplen - UDP_HDR_SIZE;

    return 1;

consume:
    rxReady = 0;
    return 0;
}

void miniudp_rx_consume( void )
{
    rxReady = 0;
}

void miniudp_send( const uint8_t *dstip, uint16_t srcport, uint16_t dstport,
                   const void *payload, uint16_t paylen )
{
    EthHdr *eth;
    IpHdr  *ip;
    UdpHdr *udp;
    uint16_t totlen, framelen;

    if ( !gwMacResolved ) return;
    if ( paylen > 1472 ) paylen = 1472;

    eth = (EthHdr *)txFrame;
    ip  = (IpHdr *)( txFrame + ETH_HDR_SIZE );
    udp = (UdpHdr *)( txFrame + ETH_HDR_SIZE + IP_HDR_SIZE );

    memcpy( eth->dst, gwMac, 6 );
    memcpy( eth->src, localMac, 6 );
    eth->type = htons( ETH_TYPE_IP );

    totlen = IP_HDR_SIZE + UDP_HDR_SIZE + paylen;
    ip->ver_ihl = 0x45;
    ip->tos     = 0;
    ip->totlen  = htons( totlen );
    ip->id      = htons( ipId++ );
    ip->frag    = 0;
    ip->ttl     = 64;
    ip->proto   = IP_PROTO_UDP;
    ip->chksum  = 0;
    memcpy( ip->srcip, myIp, 4 );
    memcpy( ip->dstip, dstip, 4 );
    ip->chksum  = ip_checksum( ip, IP_HDR_SIZE );

    udp->srcport = htons( srcport );
    udp->dstport = htons( dstport );
    udp->len     = htons( UDP_HDR_SIZE + paylen );
    udp->chksum  = 0;

    if ( paylen > 0 && payload != NULL ) {
        memcpy( txFrame + ALL_HDR_SIZE, payload, paylen );
    }

    framelen = ETH_HDR_SIZE + totlen;
    if ( framelen < 60 ) {
        memset( txFrame + framelen, 0, 60 - framelen );
        framelen = 60;
    }

    pktdrv_send( (const void far *)txFrame, framelen );
}
