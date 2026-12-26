// The filtered rows always refer to the original database order.
struct CheatView {
    enum { All=-1, Available=-2, Enabled=-3, Loose=0 };
    uint16_t rows[AR_ITEMS], folders[AR_ITEMS];
    unsigned count=0, groups=0, index=0;
    int filter=All;
    char query[25]={};

    static bool matches(const ar_item &it,const char *text) {
        if (!*text) return true;
        const size_t length=strlen(text);
        for (const char *s : {it.title,it.group,it.note})
            for (;*s;++s) if (!strncasecmp(s,text,length)) return true;
        return false;
    }
    void refresh(const ar_catalog &c) {
        count=groups=0;
        for (unsigned i=0;i<c.count;i++) {
            const auto &it=c.item[i];
            if (it.folder==i+1) folders[groups++]=i;
            if ((filter>=0 && it.folder!=filter) ||
                (filter==Available && !it.supported) ||
                (filter==Enabled && !it.enabled) || !matches(it,query)) continue;
            rows[count++]=i;
        }
        if (index>=count) index=count?count-1:0;
    }
    static void move(unsigned &pos,unsigned n,int k) {
        if (!n) return;
        if (k==KEY_UP) pos=pos?pos-1:n-1;
        if (k==KEY_DOWN) pos=(pos+1)%n;
        if (k==KEY_LEFT) pos=pos<5?0:pos-5;
        if (k==KEY_RIGHT) pos=pos+5<n?pos+5:n-1;
    }
    void chooseFolder(const ar_catalog &c) {
        const char *special[]={"All codes","Available codes","Enabled codes","No folder"};
        unsigned pos=0;
        for (;;) {
            char title[48];
            snprintf(title,sizeof title,"AR folders   %u/%u",pos+1,groups+4);
            drawMenu(title,"A Open    Left/Right Page    B Back",nullptr);
            unsigned first=pos/5*5;
            for (unsigned i=first;i<first+5 && i<groups+4;i++) {
                const char *label=i<4?special[i]:c.item[folders[i-4]].group;
                option(i-first,*label?label:"Unnamed folder",nullptr,i==pos);
            }
            ui::label(view->lower,9,139,238,"Opening a folder clears search",ice);
            const int k=input();
            if (k==KEY_B) return;
            if (k==KEY_A) {
                filter=pos<3?-1-(int)pos:pos==3?(int)Loose:c.item[folders[pos-4]].folder;
                query[0]=0;
                index=0;
                refresh(c);
                return;
            }
            move(pos,groups+4,k);
        }
    }
    void search(const ar_catalog &c) {
        static const char keys[]="ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 -'!";
        char text[sizeof query];
        strcpy(text,query);
        unsigned pos=0;
        for (;;) {
            drawMenu("Search all AR codes","A Type   B Erase   Start Find",nullptr);
            ui::label(view->lower,9,25,238,*text?text:"Name, folder or note",gold);
            for (unsigned i=0;i<40;i++) {
                int x=8+24*(i%10),y=48+23*(i/10);
                char letter[2]={keys[i]==' '?'_':keys[i],0};
                if (i==pos) View::rect(view->lower,x,y,23,19,browser::rgb(5,17,25));
                ui::label(view->lower,x,y,23,letter,i==pos?white:ice,ui::Center);
            }
            ui::label(view->lower,9,148,238,"X Cancel    Select Clear    _ Space",ice);
            int k=input(KEY_X);
            size_t n=strlen(text);
            if (k==KEY_X || (k==KEY_B && !n)) return;
            if (k==KEY_B && n) text[n-1]=0;
            if (k==KEY_SELECT) text[0]=0;
            if (k==KEY_A && n+1<sizeof text) {text[n]=keys[pos];text[n+1]=0;}
            if (k==KEY_LEFT) pos=(pos+39)%40;
            if (k==KEY_RIGHT) pos=(pos+1)%40;
            if (k==KEY_UP) pos=(pos+30)%40;
            if (k==KEY_DOWN) pos=(pos+10)%40;
            if (k==KEY_START) {
                strcpy(query,text);
                filter=All;
                index=0;
                refresh(c);
                return;
            }
        }
    }
};

static void cheatPicker(const char *name) {
    ar_catalog *c=new(std::nothrow) ar_catalog;
    CheatView *v=new(std::nothrow) CheatView;
    const char *problem=c && v?ar_catalog_open(name,c):"Not enough memory";
    if (!problem) v->refresh(*c);
    for (;;) {
        if (problem) {
            drawMenu(ar_native?"Action Replay   /   DSi":"Action Replay   /   DS mode","A / B   Back",nullptr);
            option(1,problem,nullptr,true);
            option(3,"Use an unpacked R4 database",nullptr,false);
            option(4,"DSYSTEM/usercheat.dat",nullptr,false);
            option(6,"Back up saves before use.",nullptr,false);
            while (!(input()&(KEY_A|KEY_B))) {}
            break;
        }
        char header[64];
        snprintf(header,sizeof header,"%s AR   %u/%u     %u/%u lines",ar_native?"DSi":"DS",v->count?v->index+1:0,v->count,ar_total(c),AR_LINES);
        drawMenu(header,"A Toggle   Start Save   B Back",nullptr);
        unsigned first=v->index/5*5;
        for (unsigned i=first;i<v->count && i<first+5;i++) {
            const auto &it=c->item[v->rows[i]];
            int y=23+18*(i-first);
            if (v->index==i) View::rect(view->lower,4,y,248,18,browser::rgb(4,15,24));
            ui::label(view->lower,9,y+1,203,it.title,v->index==i?white:!it.supported?browser::rgb(17,18,20):ice);
            ui::label(view->lower,213,y+1,32,!it.supported?"N/A":it.enabled?"On":"Off",
                      it.enabled?gold:ice,ui::Right);
        }
        if (v->count) {
            const auto &it=c->item[v->rows[v->index]];
            ui::label(view->lower,9,116,238,*it.group?it.group:*v->query?v->query:"Action Replay",ice);
            const char *hint=!it.supported?(it.reason?it.reason:"Unsupported code"):
                ar_native?"Use only DSi-compatible codes":*it.note?it.note:"Back up saves before use.";
            ui::label(view->lower,9,134,238,hint,gold);
        } else {
            option(1,"No matching codes",nullptr,false);
            option(2,*v->query?v->query:"Choose another folder",nullptr,false);
            option(4,"B  Show all codes",nullptr,true);
        }
        ui::label(view->lower,9,153,238,"X Folders   Y Search   Select Clear",ice);
        int k=input(KEY_X);
        if (k==KEY_B) {
            if (v->filter==CheatView::All && !*v->query) break;
            v->filter=CheatView::All;
            v->query[0]=0;
            v->index=0;
            v->refresh(*c);
        }
        if (k==KEY_X) v->chooseFolder(*c);
        if (k==KEY_Y) v->search(*c);
        if (k==KEY_A && v->count) {
            ar_toggle(c,v->rows[v->index]);
            if (v->filter==CheatView::Enabled) v->refresh(*c);
        }
        if (k==KEY_SELECT) {
            for (unsigned i=0;i<c->count;i++) c->item[i].enabled=false;
            v->refresh(*c);
        }
        if (k==KEY_START) {
            problem=ar_save_choices(name,c);
            if (!problem) break;
            drawMenu("AR choices not saved","A Retry editing   B Cancel",nullptr);
            option(1,problem,nullptr,true);
            option(3,"Select clears all codes",nullptr,false);
            int answer;
            do { answer=input(); } while (!(answer&(KEY_A|KEY_B)));
            if (answer&KEY_B) break;
            problem=nullptr;
        }
        CheatView::move(v->index,v->count,k);
    }
    delete v;
    delete c;
}
