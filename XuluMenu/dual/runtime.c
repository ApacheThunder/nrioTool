#include <stdint.h>
#define IO16(a) (*(volatile uint16_t *)(a))
#define IO32(a) (*(volatile uint32_t *)(a))
#define CTRL IO32(0x040001a4)
#define AUX IO16(0x040001a0)
#define IME IO32(0x04000208)
#define CMD IO32(0x040001a8)
#define PARAM IO32(0x040001ac)
#define FIFO IO32(0x04100010)
struct trace {uint32_t lower, upper, active, switches, reads[2], exception, addr;};
#define T ((volatile struct trace *)0x02004940)
// There is no error return in the SDK command hook. Do not return stale
// data, reset the console or touch save storage on a permanent fault.
__attribute__((noinline,noreturn)) static void stop(unsigned error) {
    T->exception=error;
    IME=0;
    // Use the main 2D backdrop. Red: busy timeout, amber: lost response,
    // magenta: address outside the ROM window. Leave ARM7 alone.
    IO32(0x04000000)=1u<<16;
    IO16(0x0400006c)=0;
    IO16(0x05000000)=error==1?31:error==2?0x21f:0x7c1f;
    for (;;) __asm__ volatile("mcr p15,0,%0,c7,c0,4" :: "r"(0) : "memory");
}
static void idle(void) {
    unsigned n=1<<21;
    while (CTRL>>31) if (!--n) stop(1);
}
static void command(unsigned op,unsigned addr) {
    CMD=(op&255)|((addr>>16)&0xff00)|(addr&0xff0000)|((addr&0xff00)<<16);
    PARAM=addr&255;
}
static int select_word(unsigned arg) {
    command(0xc1,arg);
    CTRL=0xaf000000;
    unsigned n=1<<21;
    // Inspect busy and data-ready from one sample. A second read here
    // can straddle completion and discard a valid response.
    for (;;) {
        unsigned state=CTRL;
        if(state&(1<<23))break;
        if(!(state>>31))return 0;
        if(!--n)stop(1);
    }
    (void)FIFO;
    idle();
    return 1;
}
void issue(unsigned op,unsigned addr) {
    idle();
    unsigned ime=IME;
    IME=0;
    idle();
    unsigned aux=AUX;
    if (op==0xb7) {
        T->addr=addr;
        if (addr>=0x20000000) stop(3);
        unsigned bank=addr>>28;
        T->reads[bank]++;
        if (bank!=T->active) {
            uint32_t dma[4];
            for (unsigned i=0;i<4;i++) {
                volatile uint32_t *ctl=(volatile uint32_t *)(0x040000b8+i*12);
                dma[i]=((*ctl&0xb8000000)==0xa8000000)?*ctl:0;
                if (dma[i]) *ctl=0;
            }
            AUX=0x8000;
            // Only retry an idle controller with no response. Repeat the
            // complete selector transaction while card DMA is suspended.
            for(unsigned attempt=0;;attempt++) {
                if(select_word(0x07000000) &&
                   select_word(0x08000000|(bank?T->upper:T->lower)) &&
                   select_word(0x09000000) && select_word(0x0fb40000))break;
                if(attempt)stop(2);
            }
            T->active=bank;
            ++T->switches;
            for (unsigned i=0;i<4;i++)
                if (dma[i]) IO32(0x040000b8+i*12)=dma[i];
        }
        if (bank) {
            addr-=0x10000000;
            if (addr<0x8000) addr+=0xfff8000;
            else if (addr>=0xfff8000) addr=0xfff4000+(addr&0x3fff);
        }
    }
    AUX=0xc000|(aux&0x1fff);
    command(op,addr);
    IME=ime;
}
