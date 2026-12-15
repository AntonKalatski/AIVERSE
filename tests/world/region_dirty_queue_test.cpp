#include "engine/mechanics/world/RegionDirtyQueue.h"
#include "tests/AlwaysCheck.h"
#include <cstdint>
#include <iostream>
#include <string>

using namespace aiverse;
using namespace aiverse::world;

static std::string save(RegionDirtyQueue queue) {
    std::string data;
    Archive out(&data);
    io(out,queue);
    AIVERSE_TEST_CHECK(out.ok());
    return data;
}

static void testDirtyCoalescingAndArchive() {
    World world;
    const Entity first=world.create();
    const Entity second=world.create();
    RegionDirtyQueue a;
    AIVERSE_TEST_CHECK(a.mark(first,RegionDirtyKind::Spawn));
    AIVERSE_TEST_CHECK(a.mark(first,RegionDirtyKind::Move));
    AIVERSE_TEST_CHECK(a.mark(first,RegionDirtyKind::Retire));
    AIVERSE_TEST_CHECK(a.mark(second,RegionDirtyKind::Move));
    AIVERSE_TEST_CHECK(a.entries.size()==2);
    AIVERSE_TEST_CHECK(a.marked(first) && a.marked(second));
    AIVERSE_TEST_CHECK(a.entries.at(first.packed()+1)==7);
    AIVERSE_TEST_CHECK(a.entries.at(second.packed()+1)==2);

    a.acknowledged=120;
    const auto bytes=save(a);
    RegionDirtyQueue restored;
    Archive reader(bytes);
    io(reader,restored);
    AIVERSE_TEST_CHECK(reader.ok() && reader.remaining()==0);
    AIVERSE_TEST_CHECK(restored.entries==a.entries);
    AIVERSE_TEST_CHECK(restored.acknowledged==120);
    AIVERSE_TEST_CHECK(save(restored)==bytes);

    RegionDirtyQueue preserved=restored;
    const auto original=save(preserved);
    const auto truncated=bytes.substr(0,bytes.size()-1);
    Archive shortened(truncated);
    io(shortened,preserved);
    AIVERSE_TEST_CHECK(!shortened.ok());
    AIVERSE_TEST_CHECK(save(preserved)==original);
    auto invalid=bytes;
    invalid[0]=char(99);
    Archive corrupted(invalid);
    io(corrupted,preserved);
    AIVERSE_TEST_CHECK(!corrupted.ok());
    AIVERSE_TEST_CHECK(save(preserved)==original);
}
static void testAtomicGroupCapacityAndCoalescing() {
    RegionDirtyQueue q;
    // Fill all but one pending slot, then attempt an occupied vehicle
    // batch with two new actors: no partial car/passenger notification.
    for(uint32_t i=0;i<RegionDirtyQueue::kMaxEntries-1;++i) {
        const Entity e{i,0};
        AIVERSE_TEST_CHECK(q.mark(e,RegionDirtyKind::Spawn));
    }
    AIVERSE_TEST_CHECK(q.entries.size()==RegionDirtyQueue::kMaxEntries-1);
    const std::vector<Entity> tooMany{
        {uint32_t(RegionDirtyQueue::kMaxEntries+4),0},
        {uint32_t(RegionDirtyQueue::kMaxEntries+5),0}
    };
    const auto before=q.entries;
    AIVERSE_TEST_CHECK(!q.canMarkMany(tooMany));
    AIVERSE_TEST_CHECK(!q.markMany(tooMany,RegionDirtyKind::Move));
    AIVERSE_TEST_CHECK(q.entries==before);

    // Repeated group members and already-marked actors consume no new slots.
    const std::vector<Entity> fits{
        {0,0},{0,0},{uint32_t(RegionDirtyQueue::kMaxEntries+4),0}
    };
    AIVERSE_TEST_CHECK(q.canMarkMany(fits));
    AIVERSE_TEST_CHECK(q.markMany(fits,RegionDirtyKind::Move));
    AIVERSE_TEST_CHECK(q.entries.size()==RegionDirtyQueue::kMaxEntries);
    AIVERSE_TEST_CHECK(q.entries.at(1)==
                       (uint8_t(RegionDirtyKind::Spawn)|uint8_t(RegionDirtyKind::Move)));
    AIVERSE_TEST_CHECK(q.entries.at(uint64_t(RegionDirtyQueue::kMaxEntries+5))==
                       uint8_t(RegionDirtyKind::Move));
    AIVERSE_TEST_CHECK(q.markMany(fits,RegionDirtyKind::Retire));
    AIVERSE_TEST_CHECK(!q.mark(fits[0],RegionDirtyKind(8)));
    AIVERSE_TEST_CHECK(!q.markMany(fits,RegionDirtyKind(8)));
    AIVERSE_TEST_CHECK(q.entries.size()==RegionDirtyQueue::kMaxEntries);
    AIVERSE_TEST_CHECK(q.entries.at(1)==7);
}

static void testDensePendingArchiveRoundtrip() {
    // A RegionDirtyQueue entry is exactly 9 bytes on disk, not 17.
    // This caught an incorrect minimum-stride check when reading a
    // queue with >=3 pending IDs from native ECS persistence.
    RegionDirtyQueue source;
    for(uint32_t i=0;i<1024;++i)
        AIVERSE_TEST_CHECK(source.mark(Entity{i,0},RegionDirtyKind::Spawn));
    const auto encoded=save(source);
    AIVERSE_TEST_CHECK(encoded.size()==4+8+4+1024*9);
    RegionDirtyQueue loaded;
    Archive input(encoded);
    io(input,loaded);
    AIVERSE_TEST_CHECK(input.ok() && input.remaining()==0);
    AIVERSE_TEST_CHECK(loaded.entries==source.entries);
    AIVERSE_TEST_CHECK(save(loaded)==encoded);

    // A truncated multi-entry archive must fail transactionally.
    const auto truncated=encoded.substr(0,encoded.size()-1);
    const auto before=save(loaded);
    Archive bad(truncated);
    io(bad,loaded);
    AIVERSE_TEST_CHECK(!bad.ok());
    AIVERSE_TEST_CHECK(save(loaded)==before);
}

static void testCowAndRecycledEntityKeys() {
    World world;
    world.enableCowSnapshots();
    world.setResource<RegionDirtyQueue>(RegionDirtyQueue{});
    Entity old=world.create();
    AIVERSE_TEST_CHECK(world.resource<RegionDirtyQueue>()->mark(
        old,RegionDirtyKind::Spawn));
    World snapshot=world;
    world.destroy(old);
    const Entity recycled=world.create();
    AIVERSE_TEST_CHECK(recycled.index==old.index);
    AIVERSE_TEST_CHECK(recycled.gen!=old.gen);
    AIVERSE_TEST_CHECK(world.resource<RegionDirtyQueue>()->mark(
        recycled,RegionDirtyKind::Spawn));
    const auto* queue=world.resourceConst<RegionDirtyQueue>();
    AIVERSE_TEST_CHECK(queue && queue->entries.size()==2);
    AIVERSE_TEST_CHECK(queue->marked(old) && queue->marked(recycled));
    world=snapshot;
    const auto* previous=world.resourceConst<RegionDirtyQueue>();
    AIVERSE_TEST_CHECK(previous && previous->entries.size()==1);
    AIVERSE_TEST_CHECK(previous->marked(old) && !previous->marked(recycled));
}
int main() {
    testDirtyCoalescingAndArchive();
    testDensePendingArchiveRoundtrip();
    testAtomicGroupCapacityAndCoalescing();
    testCowAndRecycledEntityKeys();
    std::cout<<"PASS region dirty queue coalescing/archive/COW rollback\n";
}
