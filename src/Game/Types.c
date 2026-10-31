// =============================================================================
//  Types.c
// =============================================================================

#include "Types.h"

udword Real32ToUdword(real32 a)
{
    udword tmp;
    memcpy(&tmp, &a, sizeof(udword));
    return tmp;
}

udword Real32ToSdword(real32 a)
{
    udword tmp;
    memcpy(&tmp, &a, sizeof(udword));
    return tmp;
}

real32 UdwordToReal32(udword a)
{
    real32 tmp;
    memcpy(&tmp, &a, sizeof(real32));
    return tmp;
}

real32 SdwordToReal32(sdword a)
{
    real32 tmp;
    memcpy(&tmp, &a, sizeof(real32));
    return tmp;
}

real32 MemsizeToReal32(memsize a)
{
    real32 tmp;
    memcpy(&tmp, &a, sizeof(real32));
    return tmp;
}
