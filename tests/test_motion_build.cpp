// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/motion_trial.h"
#include "../firmware/atlas_pro/src/ride_volume.h"
#include "atlas_history/ff.h"
#include <openssl/evp.h>
#include <fstream>
#include <vector>

namespace eur=badge::card;
using mbedtls_sha256_context=EVP_MD_CTX*;
static void mbedtls_sha256_init(EVP_MD_CTX** p){*p=EVP_MD_CTX_new();assert(*p);}
static void mbedtls_sha256_free(EVP_MD_CTX** p){EVP_MD_CTX_free(*p);}
static int mbedtls_sha256_starts_ret(EVP_MD_CTX** p,int){return !EVP_DigestInit_ex(*p,EVP_sha256(),nullptr);}
static int mbedtls_sha256_update_ret(EVP_MD_CTX** p,const uint8_t* src,size_t n){return !EVP_DigestUpdate(*p,src,n);}
static int mbedtls_sha256_finish_ret(EVP_MD_CTX** p,uint8_t* out){return !EVP_DigestFinal_ex(*p,out,nullptr);}
namespace badge::card {
struct RideDisk {RideVolume vol{10,50000,8};static RideDisk& self(){static RideDisk disk;return disk;}};
}
struct {
    bool exact=true;
    template<class F> bool volume(unsigned,F use){return use(".");}
} rideCard;
struct {
    eur::RideRefs entries;
    unsigned resets=0;
    template<class F> bool packRead(F read){return read("./");}
    void newPack(){++resets;}
    bool closed(){return true;}
    bool timetableId(){return true;}
    struct Files {eur::RideRefs* refs;};
    Files rideFiles(){return {&entries};}
} sdTerrain;
struct {int soc=85;} battery;
namespace h752 {enum class Supply {Usb};static Supply supply(decltype(battery)){return Supply::Usb;}}
static bool ready=true,sdOnly=true,rail=true,ecoActive=false,lowPower=false,tripped=false,testOwns=false,touchMap=false,redraw=false;
static struct {bool active(){return false;}} replay;
static struct {bool occupied(){return false;}} ui;
static struct {bool isIdle(){return true;}} screen;
namespace badge::phone::radio {static bool active=false;}
static unsigned esp_random(){static unsigned i=0;return ++i;}
static void serviceReceiver(){}
#include "../firmware/atlas_pro/src/motion_build.inc"

int main(){
    using namespace motionBuild;
    auto& ref=sdTerrain.entries.motion[1];
    std::vector<uint8_t> original(205*4096);
    for(unsigned i=0;i<original.size();++i)original[i]=i%241;
    Hash sha;uint8_t hash[32];assert(sha.begin() && sha.add(original.data(),original.size()) && sha.end(hash));
    for(int i=0;i<32;++i)snprintf(ref.hash+2*i,3,"%02x",hash[i]);
    ref.bytes=original.size();
    fs::path home="FIELDATLAS";
    auto file=std::string(ref.hash);
    auto src=home/"objects"/file.substr(0,2)/(file+".bin"),dest=home/"fast"/(file+".lz4");
    fs::create_directories(src.parent_path());
    std::ofstream(src,std::ios::binary).write((char*)original.data(),original.size());
    auto run=[](){for(unsigned i=0;i<25 && job.mask;++i)tick(true);assert(!job.mask);};
    command('a');assert(job.mask==2);tick(false);assert(!job.created);
    badge::phone::radio::active=true;tick(true);assert(!job.created);badge::phone::radio::active=false;
    tick(true);assert(job.created);tick(true);assert(job.offset && !fs::exists(dest));
    command('x');assert(!job.mask && !fs::exists(dest));
    command('a');tick(true);shortWrite=true;run();shortWrite=false;assert(!fs::exists(dest));
    command('1');tick(true);eur::RideDisk::self().vol.id++;run();assert(!fs::exists(dest));
    command('a');tick(true);badRead=true;run();badRead=false;assert(!fs::exists(dest));
    for(bool header:{true,false}){
        command('a');tick(true);
        while(job.mask && job.offset<ref.bytes)tick(true);
        assert(job.mask && job.created && !fs::exists(dest));
        std::fstream f(job.temp,std::ios::binary|std::ios::in|std::ios::out);
        f.seekp(header?0:job.pack.header);f.put('!');f.close();run();assert(!fs::exists(dest));
    }
    badRename=true;command('a');run();assert(!fs::exists(dest));badRename=false;
    assert(!sdTerrain.resets);
    command('a');run();assert(sdTerrain.resets==1 && fs::is_regular_file(dest));
    command('1');run();assert(sdTerrain.resets==1);
    std::vector<uint8_t> data(fs::file_size(dest));
    std::ifstream(dest,std::ios::binary).read((char*)data.data(),data.size());
    eur::PackedTimes reader;uint8_t out[4096];
    for(unsigned at=0;at<original.size();at+=4096){
        assert(reader.get(sdTerrain.entries,ref,at,out,4096,[&](bool){return badge::MapBytes{data.data(),data.size()};}));
        assert(!memcmp(out,original.data()+at,sizeof out));
    }
    assert(fs::file_size(src)==original.size());
}
