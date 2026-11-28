#include "boot-identity.h"
#include <string.h>

bool nrio_gao_identity(const uint8_t sector[512], struct nrio_gao_identity *identity)
{
    static const uint8_t prefix[] = {
        0x67, 0x61, 0x6f, 0x00, 0x00, 0x0f, 0xc2, 0x20,
        0x40, 0x12, 0x00, 0x00, 0x80, 0xe8,
    };
    static const uint8_t suffix[] = {0x21, 0xf0, 0x68};
    *identity = (struct nrio_gao_identity){0};
    if (memcmp(sector, prefix, sizeof(prefix)) ||
        memcmp(sector + 0x10, suffix, sizeof(suffix))) return false;

    identity->save_pair[0] = sector[0x0e];
    identity->save_pair[1] = sector[0x0f];
    identity->trailer = sector[0x13];
    switch ((unsigned)sector[0x0e] << 8 | sector[0x0f]) {
        case 0x6000: identity->writer_selector = 1; break;
        case 0x6b20: identity->writer_selector = 2; break;
        case 0x7433: identity->writer_selector = 3; break;
    }
    return true;
}

bool nrio_safe_usb_pid(const uint8_t data[18], uint16_t *pid)
{
    static const uint8_t prefix[] = {0x12, 0x01, 0x10, 0x01, 0, 0, 0};
    static const uint8_t suffix[] = {0x00, 0x01, 0x04, 0x20, 0x48, 0x01};
    if (memcmp(data, prefix, sizeof(prefix)) ||
        (data[7] != 0x10 && data[7] != 0x40) ||
        data[8] != 0x66 || data[9] != 0x66 ||
        memcmp(data + 12, suffix, sizeof(suffix))) return false;
    *pid = (uint16_t)data[10] | (uint16_t)data[11] << 8;
    return true;
}
