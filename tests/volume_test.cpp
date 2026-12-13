#include "engine/pack/VolumeWriter.h"
#include "tests/AlwaysCheck.h"
#include "engine/pack/Sha256.h"
#include <bit>
#include <iostream>

using namespace aiverse;
using namespace aiverse::volume;
namespace {
void rejects(auto fn) {
    try { fn(); } catch (const std::exception&) { return; }
    throw std::runtime_error("Expected an invalid volume to be rejected");
}
Field fixture(Scalar scalar) {
    Field f;
    auto& l=f.layout;
    l.size={33,19,17};
    l.scalar=scalar;
    l.channels=2;
    l.frames=3;
    l.axes.x={fromQ16(32768),{},{}};
    l.axes.z={{},{},2_fx};
    l.scale=0.25;
    l.offset=-42;
    for (uint32_t frame=0;frame<l.frames;++frame)
        for (uint32_t z=0;z<l.size.z;++z)
            for (uint32_t y=0;y<l.size.y;++y)
                for (uint32_t x=0;x<l.size.x;++x)
                    for (uint32_t c=0;c<l.channels;++c) {
                        const uint32_t n=x+3*y+7*z+61*frame+13*c;
                        const uint32_t bits=scalar==Scalar::F32 ? std::bit_cast<uint32_t>(float(n)-123.5f) : n-100;
                        for (uint32_t b=0;b<l.sampleBytes();++b) f.bytes.push_back(uint8_t(bits>>(8*b)));
                    }
    return f;
}
std::shared_ptr<pack::Pack> openPack(std::string bytes) {
    auto p=pack::Pack::open(pack::memorySource(std::move(bytes)));
    AIVERSE_TEST_CHECK(p);
    return p;
}
void streamSplitPack() {
    auto f=fixture(Scalar::I16);
    auto writer=buildPack(f);
    pack::WriteOptions options; options.threads=1; options.level=3;
    pack::SplitOptions split;
    const Block coarse{0,f.layout.levels()-1,0,0,0};
    split.base={"volume/index.bin",coarse.path()};
    split.chunkSize=8192;
    std::string base;
    std::vector<std::string> chunks;
    AIVERSE_TEST_CHECK(writer.writeSplit(base,chunks,options,split));
    auto p=openPack(std::move(base));
    Reader reader(p);
    AIVERSE_TEST_CHECK(reader.sample(0,0,0,1,0,coarse.level)==f.sample(0,0,0,1));
    rejects([&]{reader.sample(0,0,0);});
    const auto id=p->find(Block{}.path())->chunk;
    AIVERSE_TEST_CHECK(id>0 && id<=chunks.size());
    auto& chunk=chunks[id-1];
    AIVERSE_TEST_CHECK(pack::sha256(chunk.data(),chunk.size())==p->chunks().at(id-1).sha256);
    AIVERSE_TEST_CHECK(p->attachChunk(id,pack::memorySource(std::move(chunk))));
    AIVERSE_TEST_CHECK(reader.sample(0,0,0)==f.sample(0,0,0));
}
void roundTrip(Scalar type) {
    const auto f=fixture(type);
    auto writer=buildPack(f);
    std::string data;
    pack::WriteOptions opt; opt.threads=1; opt.level=3;
    pack::WriteStats stats;
    AIVERSE_TEST_CHECK(writer.writeToString(data,opt,&stats));
    AIVERSE_TEST_CHECK(stats.packBytes<stats.rawBytes);
    auto p=openPack(data);
    const size_t budget=4096*f.layout.stride();
    Reader stream(p,budget);
    AIVERSE_TEST_CHECK(stream.stats().loads==0);
    for (uint32_t t:{0,2,1,0}) {
        for (uint32_t level=0;level<f.layout.levels();++level) {
            const auto frame=stream.frame(t,level);
            const auto s=frame.layout.size;
            for (uint32_t z=0;z<s.z;++z)
                for (uint32_t y=0;y<s.y;++y)
                    for (uint32_t x=0;x<s.x;++x)
                        for (uint32_t c=0;c<2;++c)
                            AIVERSE_TEST_CHECK(frame.sample(x,y,z,c)==f.sample(x<<level,y<<level,z<<level,c,t));
            AIVERSE_TEST_CHECK(frame.layout.axes.z.z==Real::fromInt(2<<level));
        }
        for (uint32_t x:{0,15,16,31,32})
            for (uint32_t c:{0,1})
                AIVERSE_TEST_CHECK(stream.sample(x,16,16,c,t)==f.sample(x,16,16,c,t));
    }
    AIVERSE_TEST_CHECK(stream.stats().residentBytes<=budget && stream.stats().evictions && stream.stats().hits);
    rejects([&]{Reader tiny(p,budget-1);});
    rejects([&]{stream.frame(0,0,128);});
    rejects([&]{stream.sample(33,0,0);});
    rejects([&]{stream.sample(0,0,0,2);});
    rejects([&]{stream.frame(3);});
    rejects([&]{stream.frame(0,f.layout.levels());});
    const auto entry=p->find(Block{}.path());
    AIVERSE_TEST_CHECK(entry && entry->codec==pack::Codec::Zstd);
    data.at(entry->offset)^=1;
    Reader damaged(openPack(std::move(data)));
    rejects([&]{damaged.sample(0,0,0);});
    AIVERSE_TEST_CHECK(damaged.stats().residentBytes==0);
}
} // namespace
int main() {
    streamSplitPack();
    for (auto type:{Scalar::U8,Scalar::I8,Scalar::U16,Scalar::I16,Scalar::U32,Scalar::I32,Scalar::F32})
        roundTrip(type);
    Field f; f.bytes={255};
    AIVERSE_TEST_CHECK(f.sample(0,0,0)==255);
    f.layout.scalar=Scalar::I8;
    AIVERSE_TEST_CHECK(f.sample(0,0,0)==-1);
    f.layout.axes.y=f.layout.axes.x;
    rejects([&]{buildPack(f);});
    f.layout=Layout{}; f.bytes.clear();
    rejects([&]{buildPack(f);});
    f.layout.size.x=0;
    rejects([&]{f.layout.validate();});
    std::cout<<"Verified volume formats, block edges, LODs, series, cache eviction and corrupted data\n";
}
