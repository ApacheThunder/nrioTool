// SPDX-License-Identifier: GPL-3.0-or-later
// Only ordinary, unpartitioned logical images are accepted. No device IO.
#include "diagnostics/fat-audit.h"
#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>
namespace fs=std::filesystem;
using Bytes=std::vector<uint8_t>;
static std::ifstream input;
static void require(bool success,const char* reason)
{
    if (!success) throw std::runtime_error(reason);
}
static bool readSector(uint32_t sector,uint8_t* data)
{
    return bool(input.seekg(uint64_t(sector)*512).read((char*)data,512));
}
struct Volume : fa_volume {
    Volume():fa_volume{} {}
    ~Volume() { fa_free(this); }
};
static void readAt(std::ifstream& f,uint64_t pos,Bytes& buf)
{
    require(bool(f.seekg(pos).read((char*)buf.data(),buf.size())),"Short read");
}
static void save(const fs::path& path,const Bytes& buf)
{
    std::ofstream out(path,std::ios::binary);
    out.write((const char*)buf.data(),buf.size());
    out.close();
    require(bool(out),"Output write failed");
    std::ifstream back(path,std::ios::binary);
    Bytes verify(buf.size());
    readAt(back,0,verify);
    require(buf==verify,"Fragment verification failed");
}
static bool occupied(const Volume& v,unsigned c)
{
    for (auto fat:v.fat)
        if (fat[2*c] || fat[2*c+1]) return true;
    return false;
}
// Stock DSGB formatters can set the BPB label without creating a root
// entry. Clear only that known placeholder on the output image.
static bool staleLabel(const Volume& v)
{
    if (v.boot[38]!=0x29 || memcmp(v.boot+43,"FLASHFORMAT",11)) return false;
    uint8_t sector[512];
    for (unsigned i=0;i<v.root_entries;i++) {
        if (!(i%16)) require(readSector(v.root+i/16,sector),"Root read failed");
        auto e=sector+32*(i%16);
        if (!e[0]) return true;
        if (e[0]!=0xe5 && e[11]!=15 && (e[11]&8)) return false;
    }
    return true;
}
// Generate expected output twice, once to publish and once for comparison.
static void transfer(const Volume& v,const fs::path& path,bool verify,bool clearLabel)
{
    std::ofstream out;
    std::ifstream back;
    if (verify) back.open(path,std::ios::binary);
    else out.open(path,std::ios::binary);
    Bytes buf,other;
    for (uint32_t start=0;start<v.sectors;) {
        unsigned n=std::min(2048u,v.sectors-start);
        buf.resize(n*512);
        readAt(input,uint64_t(start)*512,buf);
        if (!start && clearLabel) memcpy(buf.data()+43,"NO NAME    ",11);
        for (unsigned i=0;i<n;++i) {
            unsigned lba=start+i;
            if (lba<v.start || lba>=v.root) continue;
            unsigned index=lba-v.start,first=(index%v.size)*256;
            auto dst=buf.data()+512*i;
            require(!memcmp(dst,v.fat[index/v.size]+2*first,512),"Source FAT changed");
            for (unsigned j=0;j<256 && first+j<v.limit;++j) {
                uint16_t link=v.proposed[first+j];
                dst[2*j]=uint8_t(link);
                dst[2*j+1]=uint8_t(link>>8);
            }
        }
        if (verify) {
            other.resize(buf.size());
            readAt(back,uint64_t(start)*512,other);
            require(buf==other,"Readback mismatch");
        } else require(bool(out.write((const char*)buf.data(),buf.size())),"Image write failed");
        start+=n;
    }
    if (!verify) {
        out.close();
        require(bool(out),"Output close failed");
    }
}
int main(int argc,char** argv) try
{
    if (argc<2 || argc>3) {
        std::cerr<<"Usage: fat-rebuild INPUT.img [NEW_FOLDER]\n";
        return 2;
    }
    fs::path source=argv[1];
    require(fs::is_regular_file(source),"Expected a logical FAT image file");
    auto bytes=fs::file_size(source);
    require(bytes>0 && bytes%512==0 && bytes<=0x100000000ULL,"Invalid image size");
    input.open(source,std::ios::binary);
    fa_io io{uint32_t(bytes/512),0,false,readSector,nullptr,nullptr};
    Volume v;
    require(fa_scan(&io,&v,nullptr,false) && v.sectors==io.capacity,
            "Expected an exact, unpartitioned FAT volume");
    std::cout<<"FAT"<<v.bits<<", differences "<<v.differ<<", conflicts "<<v.conflict<<"\n";
    require(v.proposed,"No unique supported FAT16 reconstruction. No output created.");
    std::cout<<"Candidate covers "<<v.result.files<<" files, "<<v.result.dirs
             <<" directories. Unreferenced clusters: "<<v.fragments<<"\n";
    if (argc==2) return 0;
    fs::path dir=argv[2];
    require(fs::create_directory(dir),"Use a new output folder");
    const auto clusterBytes=v.spc*512u;
    require(fs::space(dir).available>=bytes+uint64_t(v.fragments)*clusterBytes,
            "Insufficient space for image and fragments");
    Bytes cluster(clusterBytes);
    for (unsigned c=2;c<v.limit;++c) {
        if (v.proposed[c] || !occupied(v,c)) continue;
        readAt(input,uint64_t(v.data)*512+uint64_t(c-2)*clusterBytes,cluster);
        save(dir/("cluster-"+std::to_string(c)+".chk"),cluster);
    }
    auto temp=dir/"rebuilt.part";
    bool clearLabel=staleLabel(v);
    if (clearLabel) std::cout<<"Removing unmatched FLASHFORMAT boot label in the copy.\n";
    transfer(v,temp,false,clearLabel);
    transfer(v,temp,true,clearLabel);
    Volume again;
    require(fa_scan(&io,&again,nullptr,false) && fa_compare(&v,&again),
            "Source directory or FAT changed");
    input.close();
    input.open(temp,std::ios::binary);
    Volume result;
    require(fa_scan(&io,&result,nullptr,false) && !result.differ && !result.errors &&
            !result.result.lost && !result.result.bad && result.result.files==v.result.files &&
            result.result.dirs==v.result.dirs && result.result.dirs_crc==v.result.dirs_crc,
            "Rebuilt volume failed verification");
    input.close();
    fs::rename(temp,dir/"rebuilt.img");
    std::cout<<"Verified rebuilt.img. Keep the original image and all .chk files.\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr<<e.what()<<"\n";
    return 1;
}
