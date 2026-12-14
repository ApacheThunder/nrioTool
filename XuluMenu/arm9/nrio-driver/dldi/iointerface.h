#ifndef NRIO_IOINTERFACE_H
#define NRIO_IOINTERFACE_H

#include "../nrio.h"

/* The six standard callbacks used by the DS-Homebrew common DLDI header. */
bool DLDI_Startup(void);
bool DLDI_IsInserted(void);
bool DLDI_ReadSectors(u32 sector, u32 count, void *buffer);
bool DLDI_WriteSectors(u32 sector, u32 count, const void *buffer);
bool DLDI_ClearStatus(void);
bool DLDI_Shutdown(void);

#endif
