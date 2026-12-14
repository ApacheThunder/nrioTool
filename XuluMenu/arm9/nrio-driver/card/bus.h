#ifndef NRIO_CARD_BUS_H
#define NRIO_CARD_BUS_H

#include "../nrio.h"

/* Slot-1 commands and data transfers used by the NAND layer.
 * The caller owns the card bus. Wait failures latch the driver fault.
 */
void nrio_use_stock_map_transfers(bool enabled);
bool nrio_wait_card_data(void);
bool nrio_wait_card_idle(void);
int nrio_read_nand_id(u32 *id);
void nrio_send_nand_command(u32 command);
void nrio_command_52(u32 column);
void nrio_command_55(u32 pages);
void nrio_wait_nand(void);
u8 nrio_read_status(void);

void nrio_read_nand_spare(u32 *output);
void nrio_read_nand_sector(u32 *output, u32 sector);
void nrio_read_nand_sector_with_ecc(u8 *output, u32 sector, u8 *ecc);
void nrio_write_nand_sector_raw(const u8 *input, u32 sector);
void nrio_write_nand_sector_with_ecc(const u8 *input, u32 sector, u8 *ecc);
void nrio_finish_nand_write(const u32 *spare);
void nrio_erase_nand_block(void);

#endif
