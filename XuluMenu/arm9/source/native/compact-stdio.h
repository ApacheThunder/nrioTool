#pragma once

// The DS image must fit the six stock uDisk allocations. These callers
// only format integers and strings. Keep stdio intact for host tests.
#if defined(ARM9) && !defined(XULU_STANDALONE_TWL)
#define printf iprintf
#define snprintf sniprintf
#endif
