#include <initializer_list>
#include "ui/operation-view.h"
#include "ui/disk-save-view.h"
#include "ui/guided-setup.h"
#include <cassert>
#include "udisk/menu/udisk-upgrade-check.h"

static uint8_t pixels[256*192], art[256*192];
static uint16_t pal[256], original[256];
static bool render;
static unsigned count;

void OperationPage(bool upper,const char *title,const char *body,const char *prompt,const char *cancel) {
    assert(upper==(count%2==0));
    ++count;
    assert(ui::measure(title)<=236);
    assert(ui::measure(prompt)<=(cancel?147:244));
    if (cancel) assert(ui::measure(cancel)<=84);
    char lines[384];
    assert(strlen(body)<sizeof lines);
    strcpy(lines,body);
    unsigned rows=0;
    for (auto line=strtok(lines,"\n");line;line=strtok(nullptr,"\n")) {
        ++rows;
        bool emphasis=*line=='!';
        if (emphasis || *line=='#') ++line;
        if (ui::measure(line)>(emphasis?224:228)) fprintf(stderr,"Too wide: %s\n",line);
        assert(ui::measure(line)<=(emphasis?224:228));
    }
    assert(rows<=7);
    browserArt::Canvas canvas{pixels,art};
    operation::render(canvas,title,body,prompt,cancel);
    if (render) fwrite(pixels,sizeof pixels,1,stdout);
}
int main(int argc,char **argv) {
    render=argc==2 && !strcmp(argv[1],"--render");
    if (render) {
        assert(fread(original,sizeof original,1,stdin)==1);
        assert(fread(art,sizeof art,1,stdin)==1);
    }
    browserArt::colors(pal,original);
    if (render) fwrite(pal,sizeof pal,1,stdout);
    diskview::pending(true,false);
    diskview::pending(true,true);
    diskview::pending(false,false);
    diskview::boot();
    for (auto state:{DiskSave::MountError,DiskSave::Interrupted,DiskSave::ReadError,DiskSave::Unknown})
        diskview::blocked(state);
    assert(count==16);
    if (!render) {
        diskview::blocked(DiskSave::NoMap);
        OperationPage(true,"XuluMenu status",NRIO_MENU_NO_MAP,"A / B   Back",nullptr);
        OperationPage(false,"Save check stopped",NRIO_DISK_NO_MAP,"A / B   Back",nullptr);
        char body[224];
        snprintf(body,sizeof body,NRIO_LEGACY_CONFIRM,0x061e4b2aul,"sd:/nrioFiles/region-999");
        assert(strstr(body,"Target CRC\t061E4B2A\n")==body);
        OperationPage(true,"Install XuluDisk",body,"L + R + A   Write","B  Cancel");
        OperationPage(false,"Write complete",NRIO_LEGACY_DONE,"A / B   Back",nullptr);
        snprintf(body,sizeof body,NRIO_LEGACY_REVIEW,0x061e4b2aul,3ul);
        assert(strstr(body,"3\nNeeds uDisk 1.45") && strstr(body,"erases files and saves"));
        assert(strlen(body)<sizeof body-1);
        assert(strstr(body,"Target CRC\t061E4B2A\n")==body);
        OperationPage(true,"Review passed",body,"A / B   Back",nullptr);
        OperationPage(false,"Review passed","Target CRC\t061E4B2A\nLocal XuluDisk build","A / B   Back",nullptr);
        OperationPage(true,"XuluDisk Manager",NRIO_DISK_INSTALLED,"A / B   Back",nullptr);
        OperationPage(false,"Install XuluMenu","Game saves stay in place.\n#On uDisk 1.45\nNo firmware update needed.","A  Install","B  Cancel");
        for (auto target:{NRIO_SETUP_PATCH,NRIO_SETUP_LINKER,NRIO_SETUP_STOCK,NRIO_SETUP_FORMAT,NRIO_SETUP_UNKNOWN}) {
            OperationPage(true,"Guided Setup",guided::stepText(target),"B   Exit setup",nullptr);
            OperationPage(false,"Guided Setup",guided::backupText(target,false,false),"B   Exit setup",nullptr);
        }
        OperationPage(true,"Guided Setup",guided::backupText(NRIO_SETUP_UNKNOWN,true,false),"B   Exit setup",nullptr);
        OperationPage(false,"Guided Setup",guided::backupText(NRIO_SETUP_UNKNOWN,false,true),"B   Exit setup",nullptr);
        OperationPage(true,"Guided Setup",guided::installText,"B   Exit setup",nullptr);
        OperationPage(false,"Guided Setup",guided::restoreText,"B   Exit setup",nullptr);
        OperationPage(true,"Manual setup",guided::manualText,"B   Exit setup",nullptr);
        OperationPage(false,"Manual review",guided::manualDiskText,"B   Exit setup",nullptr);
        puts("PASS disk menus, legacy backup and format warnings, screen and control bounds");
    }
}
