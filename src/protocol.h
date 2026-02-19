#ifndef PROTOCOL_H
#define PROTOCOL_H

#include "miniudp.h"

#define RSHELL2_PORT     8888
#define MAX_PAYLOAD      1400

#define PKT_SCREEN_ROW   0x01
#define PKT_CURSOR       0x02
#define PKT_KEY          0x03
#define PKT_CMD          0x04
#define PKT_CMD_OUT      0x05
#define PKT_CMD_DONE     0x06
#define PKT_PING         0x07
#define PKT_PONG         0x08
#define PKT_HELLO        0x09
#define PKT_WELCOME      0x0A
#define PKT_FILE_DATA    0x0B
#define PKT_FILE_END     0x0C

#pragma pack( push, 1 )

typedef struct {
    uint8_t  type;
    uint8_t  seq;
    uint16_t len;
} PktHdr;

typedef struct {
    uint16_t exitcode;
} CmdDone;

#pragma pack( pop )

#define PKT_HDR_SIZE  sizeof( PktHdr )

#endif
