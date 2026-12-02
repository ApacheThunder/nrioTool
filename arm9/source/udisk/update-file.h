#ifndef NRIO_UPDATE_FILE_H
#define NRIO_UPDATE_FILE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Keep the existing builder's 2 MiB packed-file ceiling. */
size_t udisk_update_file_size(size_t raw_bytes);

/* Write complete 515-byte records and pad the decoded image to a full
   128 KiB allocation. The caller is responsible for closing the streams. */
bool udisk_build_update_file(FILE *input, FILE *output, size_t raw_bytes,
                             void (*progress)(size_t remaining));

#ifdef __cplusplus
}
#endif

#endif
