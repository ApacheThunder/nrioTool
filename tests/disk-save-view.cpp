#include <initializer_list>
#include "ui/operation-view.h"
#include "ui/disk-save-view.h"
#include <cassert>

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
    if (!render) puts("PASS 16 themed screens and control bounds");
}
