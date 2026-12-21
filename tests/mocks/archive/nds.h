#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
#ifdef NRIO_TEST_DSI
static inline bool isDSiMode(void) { return true; }
#else
static inline bool isDSiMode(void) { return false; }
#endif
