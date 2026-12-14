#ifndef NRIO_XULU_INSTALL_H
#define NRIO_XULU_INSTALL_H

#include "udisk-setup-io.h"

// Last homebrew-only wrapper built by nrioTool before the retail update.
static const struct nrio_file_id nrio_legacy_xulu = {248384, UINT32_C(0xf8ac4906)};

enum nrio_xulu_result {
    NRIO_XULU_OK, NRIO_XULU_ALREADY, NRIO_XULU_UNCHANGED,
    NRIO_XULU_ALIAS_CONFLICT, NRIO_XULU_ERROR, NRIO_XULU_RESTORE_FAILED,
};

bool nrio_match_xulu_wrapper(const char *path, struct nrio_file_id current,
                             struct nrio_file_id *matched);

enum nrio_xulu_result nrio_restore_stock_menu(const char *root,
    struct nrio_file_id legacy_launcher, struct nrio_file_id stock, nrio_file_source stream,
    unsigned stock_asset);
#endif
