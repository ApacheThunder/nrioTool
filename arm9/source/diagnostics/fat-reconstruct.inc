// Diagnostic only. Never change v->fat, eligibility, journal or write callbacks.
// A directory has no length evidence, so do not guess between competing tails.
// Reserve every directory cluster and every file head before resolving links.
static bool available_link(const struct fa_volume *v,const uint16_t *remaining,
                           uint32_t c,uint32_t next)
{
    return valid(v,next) && next!=c && !remaining[next] &&
           !(v->mark[next]&DIRECTORY) &&
           (value(v,0,next) || value(v,1,next));
}

// Reject a branch that cannot reach an observed end at the exact file
// length. Another fork or exhausted work budget means "still possible".
static bool possible_tail(const struct fa_volume *v,const uint16_t *left,
                          unsigned c,unsigned need,unsigned *budget)
{
    while (*budget && need) {
        --*budget;
        unsigned a=value(v,0,c), b=value(v,1,c);
        if (need==1) return a>=0xfff8 || b>=0xfff8;
        bool x=available_link(v,left,c,a), y=available_link(v,left,c,b);
        if (!x && !y) return false;
        if (x && y && a!=b) return true;
        c=x?a:b;
        --need;
    }
    return true;
}

static void reconstruct(struct scan *s)
{
    struct fa_volume *v=s->v;
    uint16_t *left=s->remaining;
    if (v->result.entries || memcmp(v->fat[0],v->fat[1],4) ||
        value(v,0,0)!=(0xff00u|v->boot[21]) || value(v,0,1)<0xfff8) return;
    uint16_t *out=calloc(v->limit,sizeof *out);
    if (!out) return;
    out[0]=value(v,0,0);
    out[1]=value(v,0,1);
    for (uint32_t c=2;c<v->limit;c++) {
        uint32_t a=value(v,0,c),b=value(v,1,c);
        if (a==bad(v) || b==bad(v)) goto stop;
        if (!(v->mark[c]&DIRECTORY)) continue;
        if (left[c] || (a && b && a!=b)) goto stop;
        uint32_t next=a?a:b;
        if (next<0xfff8 && (!valid(v,next) || !(v->mark[next]&DIRECTORY))) goto stop;
        out[c]=next;
    }
    // A length of one requires an observed end marker. Longer chains
    // need an unused successor. Defer forks until other files claim a
    // branch. A fixed point with multiple solutions has no proposal.
    unsigned budget=16*v->limit;
    for (unsigned pass=0;pass<128;pass++) {
        bool progress=false,pending=false;
        for (uint32_t i=2;i<v->limit;i++) {
            if (!left[i] || out[i]) continue;
            uint32_t c=i;
            while (true) {
                uint32_t a=value(v,0,c),b=value(v,1,c);
                if (left[c]==1) {
                    if (a<0xfff8 && b<0xfff8) goto stop;
                    out[c]=a>=0xfff8?a:b;
                    progress=true;
                    break;
                }
                bool x=available_link(v,left,c,a), y=available_link(v,left,c,b);
                if (x && y && a!=b) {
                    x=possible_tail(v,left,a,left[c]-1,&budget);
                    y=possible_tail(v,left,b,left[c]-1,&budget);
                }
                if (!x && !y) goto stop;
                if (x && y && a!=b) { pending=true; break; }
                uint32_t next=x?a:b;
                out[c]=next;
                left[next]=left[c]-1;
                progress=true;
                c=next;
            }
        }
        if (!pending) {
            for (uint32_t c=2;c<v->limit;c++)
                if (!out[c] && (value(v,0,c)||value(v,1,c))) ++v->fragments;
            v->proposed=out;
            return;
        }
        if (!progress) break;
    }
stop:
    free(out);
}
