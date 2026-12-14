#ifndef XULU_RETAIL_HEADER_H
#define XULU_RETAIL_HEADER_H

#ifdef __cplusplus
extern "C" {
#endif
enum XuluNdsKind {
    XULU_NDS_HOMEBREW,
    XULU_NDS_RETAIL,
    XULU_NDS_TWL_ENHANCED,
    XULU_NDS_TWL_ONLY
};

enum XuluNdsKind xuluNdsKind(const char *path);
#ifdef __cplusplus
}
#endif
#endif
