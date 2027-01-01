// Run in an empty temporary directory, with fat: and cart: on one fixture.
#include "../arm9/source/xulu-config.h"
#include <cassert>
#include <string>
static void put(const char *path,const std::string &s) {
    FILE *f=fopen(path,"wb");
    assert(f && fwrite(s.data(),1,s.size(),f)==s.size() && !fclose(f));
}
int main() {
    using namespace browser;
    assert(!mkdir("cart:",0777) && !symlink("cart:","fat:"));
    XuluConfig c;
    assert(c.load() && c.prefs.value[AutoXMenu] && !c.prefs.value[BootVerbose]);
    assert(!c.save());
    assert(c.load() && c.original);
    c.prefs.value[AutoXMenu]=0;
    c.prefs.value[SaveDetails]=1;
    assert(!c.prefs.value[CheckGameData]);
    assert(!c.prefs.value[SeparateDSiSaves]);
    c.prefs.value[SeparateDSiSaves]=1;
    c.prefs.value[CheckGameData]=0;
    c.prefs.value[BootVerbose]=1;
    assert(!c.save());
    readState();
    assert(!prefs.value[AutoXMenu] && prefs.value[SaveDetails] && prefs.value[BootVerbose]);
    assert(!prefs.value[CheckGameData]);
    assert(prefs.value[SeparateDSiSaves]);
    prefs.value[SeparateDSiSaves]=0;
    prefs.value[CheckGameData]=1;
    prefs.value[BootVerbose]=0;
    prefs.value[AutoXMenu]=1;
    assert(storeState(true) && c.load() && c.prefs.value[AutoXMenu] && !c.prefs.value[BootVerbose]);
    assert(c.prefs.value[CheckGameData]);
    assert(!c.prefs.value[SeparateDSiSaves]);
    const std::string raw="; note\r\nUnknown=A\r\nTheme=NightSky\r\nautoxmenu=1\r\nVolume=3";
    put(c.live,raw);
    assert(c.load() && c.prefs.value[Volume]==3);
    c.prefs.value[AutoXMenu]=0;
    assert(!c.save());
    assert(!strncmp(c.text,"; note\r\nUnknown=A\r\nTheme=NightSky\r\nautoxmenu=0\r\nVolume=3",raw.size()));
    readState();
    assert(!strcmp(prefs.theme,"NightSky") && !prefs.value[AutoXMenu]);
    assert(!unlink(c.live) && c.load() && !c.original && c.prefs.value[AutoXMenu]);
    assert(!c.save() && !unlink(c.backup) && !mkdir(c.backup,0777));
    XuluConfig before=c;
    c.prefs.value[Volume]=0;
    assert(c.save() && before.matches(c.live));
    assert(!rmdir(c.backup) && !unlink(c.temp) && !mkdir(c.temp,0777));
    assert(c.save() && before.matches(c.live));
    put(c.live,"AutoXMenu=9\n"); assert(!c.load());
    put(c.live,std::string(4096,'x')); assert(!c.load());
    puts("PASS nrioTool and XuluMenu settings round trip, backup, preservation and failures");
}
