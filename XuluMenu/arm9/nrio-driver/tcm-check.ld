/* Use the SDK linker script. Protect the existing ARM9 stack from growth
   in the app's DTCM data and the driver's zero-initialized workspace. */
ASSERT(__sbss_end <= __sp_usr - 0x1000,
       "XuluMenu needs at least 4 KiB of ARM9 stack below __sp_usr")
