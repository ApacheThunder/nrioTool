#include <nds.h>
int main(void)
{
    irqInit();
    fifoInit();
    installSystemFIFO();
    irqEnable(IRQ_VBLANK);
    for (;;)
        swiWaitForVBlank();
}
