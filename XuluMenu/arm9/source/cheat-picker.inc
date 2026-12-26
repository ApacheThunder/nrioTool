// Shared Game Info styling and input. Selections are off until Start saves.
static void cheatPicker(const char *name) {
    ar_catalog *c=new(std::nothrow) ar_catalog;
    const char *problem=c?ar_catalog_open(name,c):"Not enough memory";
    unsigned index=0;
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
        char header[48];
        snprintf(header,sizeof header,"%s AR   %u/%u     %u/%u lines",ar_native?"DSi":"DS",index+1,c->count,ar_total(c),AR_LINES);
        drawMenu(header,"A Toggle   Start Save   B Back",nullptr);
        unsigned first=index/5*5;
        for (unsigned i=first;i<c->count && i<first+5;i++) {
            const auto &it=c->item[i];
            int y=23+18*(i-first);
            if (index==i) View::rect(view->lower,4,y,248,18,browser::rgb(4,15,24));
            ui::label(view->lower,9,y+1,203,it.title,index==i?white:ice);
            ui::label(view->lower,213,y+1,32,!it.supported?"N/A":it.enabled?"On":"Off",
                      it.enabled?gold:ice,ui::Right);
        }
        const auto &it=c->item[index];
        ui::label(view->lower,9,116,238,ar_native?"Use only DSi-compatible codes":it.group[0]?it.group:"Action Replay   /   DS mode",ar_native?gold:ice);
        ui::label(view->lower,9,134,238,!it.supported?"Unsupported code or size":it.note[0]?it.note:ar_native && it.group[0]?it.group:"Back up saves before use.",gold);
        ui::label(view->lower,9,153,238,"Left/Right page   Select all off",ice);
        int k=input();
        if (k&KEY_B) break;
        if (k==KEY_A) ar_toggle(c,index);
        if (k==KEY_SELECT) for (unsigned i=0;i<c->count;i++) c->item[i].enabled=false;
        if (k==KEY_START) {
            problem=ar_save_choices(name,c);
            if (!problem) break;
            // Keep the edited selection available after a failed save.
            drawMenu("AR choices not saved","A Retry editing   B Cancel",nullptr);
            option(1,problem,nullptr,true);
            option(3,"Select clears all codes",nullptr,false);
            int answer;
            do { answer=input(); } while (!(answer&(KEY_A|KEY_B)));
            if (answer&KEY_B) break;
            problem=nullptr;
            continue;
        }
        if (k==KEY_UP) index=index?index-1:c->count-1;
        if (k==KEY_DOWN) index=(index+1)%c->count;
        if (k==KEY_LEFT) index=index<5?0:index-5;
        if (k==KEY_RIGHT) index=index+5<c->count?index+5:c->count-1;
    }
    delete c;
}
