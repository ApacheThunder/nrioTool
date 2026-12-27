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
static void stop(unsigned error) {
    T->exception=error;
    for (;;) {}
}
static void idle(void) {
    unsigned n=1<<21;
    while (CTRL>>31) if (!--n) stop(1);
}
static void command(unsigned op,unsigned addr) {
    CMD=(op&255)|((addr>>16)&0xff00)|(addr&0xff0000)|((addr&0xff00)<<16);
    PARAM=addr&255;
}
static void select_word(unsigned arg) {
    command(0xc1,arg);
    CTRL=0xaf000000;
    unsigned n=1<<21;
    while (!(CTRL&(1<<23))) if (!(CTRL>>31)||!--n) stop(2);
    (void)FIFO;
    idle();
}
void issue(unsigned op,unsigned addr) {
    idle();
    unsigned ime=IME;
    IME=0;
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
            select_word(0x07000000);
            select_word(0x08000000|(bank?T->upper:T->lower));
            select_word(0x09000000);
            select_word(0x0fb40000);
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
