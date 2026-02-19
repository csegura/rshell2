#ifndef MINIUDP_H
#define MINIUDP_H

#include <dos.h>
#include <string.h>
#include <sys/types.h>

/* Watcom's sys/types.h provides uint8_t, uint16_t, uint32_t */

#define htons(x)  ( (uint16_t)( ((x) >> 8) | ((x) << 8) ) )
#define ntohs(x)  htons(x)

#define ETH_HDR_SIZE  14
#define IP_HDR_SIZE   20
#define UDP_HDR_SIZE  8
#define ALL_HDR_SIZE  ( ETH_HDR_SIZE + IP_HDR_SIZE + UDP_HDR_SIZE )

#define ETH_TYPE_IP   0x0800
#define ETH_TYPE_ARP  0x0806
#define IP_PROTO_UDP  17

#pragma pack( push, 1 )

typedef struct {
    uint8_t  dst[6];
    uint8_t  src[6];
    uint16_t type;
} EthHdr;

typedef struct {
    uint8_t  ver_ihl;
    uint8_t  tos;
    uint16_t totlen;
    uint16_t id;
    uint16_t frag;
    uint8_t  ttl;
    uint8_t  proto;
    uint16_t chksum;
    uint8_t  srcip[4];
    uint8_t  dstip[4];
} IpHdr;

typedef struct {
    uint16_t srcport;
    uint16_t dstport;
    uint16_t len;
    uint16_t chksum;
} UdpHdr;

typedef struct {
    uint16_t hw_type;
    uint16_t proto_type;
    uint8_t  hw_len;
    uint8_t  proto_len;
    uint16_t oper;
    uint8_t  sender_mac[6];
    uint8_t  sender_ip[4];
    uint8_t  target_mac[6];
    uint8_t  target_ip[4];
} ArpPkt;

#pragma pack( pop )

/* Received UDP payload info (filled by miniudp_process) */
typedef struct {
    uint8_t  srcip[4];
    uint16_t srcport;
    uint16_t dstport;
    const uint8_t *payload;
    uint16_t paylen;
} UdpRxInfo;

extern uint8_t myIp[4];
extern uint8_t gwIp[4];
extern uint8_t gwMac[6];
extern int     gwMacResolved;

void miniudp_init( void );
int  miniudp_process( UdpRxInfo *info );
void miniudp_send( const uint8_t *dstip, uint16_t srcport, uint16_t dstport,
                   const void *payload, uint16_t paylen );
void miniudp_rx_consume( void );
void miniudp_arp_request( const uint8_t *targetip );
uint16_t ip_checksum( const void *data, int len );

#endif
