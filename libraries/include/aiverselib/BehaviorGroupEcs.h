#pragma once
#include <aiverselib/BehaviorBlackboardEcs.h>
#include <aiverselib/BehaviorGroup.h>
#include <aiverselib/BehaviorBudgetEcs.h>

namespace aiverse::lib {
struct AiGroupPlanComponent {AiGroupPlan plan;};
inline void io(Archive& a,AiGroupPlanComponent& c) {
    auto& p=c.plan;
    if (a.writing() && !validAiGroupPlan(p)) {a.fail();return;}
    a(p.revision,p.publishedAt,p.expiresAt,p.goal,p.leader,p.active);
    std::uint32_t count=static_cast<std::uint32_t>(p.assignments.size());
    a(count);
    if (!a.ok() || count>aiGroupRoleLimit) {a.fail();return;}
    if (!a.writing()) p.assignments.resize(count);
    for (auto& row:p.assignments) a(row.task,row.member);
    if (!a.ok() || !validAiGroupPlan(p)) a.fail();
}
inline void registerAiGroupComponent(Simulation& sim) {
    sim.registerPersistentComponent<AiGroupPlanComponent>("ai.group.plan",1);
}
inline bool aiGroupMember(const World& world,Entity group,Entity member) {
    if (!world.alive(group) || !world.alive(member) ||
        !world.tryGetConst<AiBlackboardComponent>(group)) return false;
    const auto* ref=world.tryGetConst<AiBlackboardRefComponent>(member);
    return ref && ref->board==group;
}
// A blackboard reference defines this coordination scope, not permission.
// Owner authorization validates current group membership, goal, task IDs,
// suitability/eligibility snapshots and budget. Callback must not mutate.
template<class Authorize>
AiGroupStatus updateAiGroupPlan(Simulation& sim,Entity group,std::uint64_t revision,
    std::uint64_t goal,std::uint64_t ttl,std::span<const AiGroupMember> members,
    std::span<const AiGroupRole> roles,std::uint16_t margin,std::uint32_t budget,Authorize authorize) {
    auto& world=sim.world();
    const World& read=world;
    const auto* current=read.tryGetConst<AiGroupPlanComponent>(group);
    if (!current || !read.tryGetConst<AiBlackboardComponent>(group) ||
        current->plan.revision!=revision || !goal || !ttl ||
        members.size()>aiGroupMemberLimit || roles.size()>aiGroupRoleLimit) return AiGroupStatus::Invalid;
    for (const auto& member:members)
        if (!aiGroupMember(read,group,Entity::fromPacked(member.id))) return AiGroupStatus::Invalid;
    if (!authorize(group,goal,members,roles,budget)) return AiGroupStatus::Invalid;
    // Same scheduler, independent advisory channel; a denied or exhausted
    // evaluation cannot bypass the global budget through this ECS API.
    if (!consumeAiChannel(world,group,sim.tick(),AiChannel::Group,budget))
        return AiGroupStatus::BudgetExceeded;
    // No optional local: GCC -Wmaybe-uninitialized flags copying a disengaged std::optional.
    const auto proposed=proposeAiGroup(members,roles,currentAiGroup(current->plan,sim.tick())?
        std::optional<std::uint64_t>(current->plan.leader):std::nullopt,margin,budget);
    if (proposed.status!=AiGroupStatus::Complete) return proposed.status;
    auto staged=current->plan;
    if (!publishAiGroup(staged,revision,goal,sim.tick(),ttl,proposed)) return AiGroupStatus::Invalid;
    auto* out=world.tryGet<AiGroupPlanComponent>(group);
    if (!out) return AiGroupStatus::Invalid;
    out->plan=std::move(staged);
    return AiGroupStatus::Complete;
}
// No stale generation or departed member may be served as a live recommendation.
// Return a detached copy; actual task claim belongs to existing task/slot owner.
inline std::optional<AiGroupPlan> readAiGroupPlan(const Simulation& sim,Entity member) {
    const auto& world=sim.world();
    const auto* ref=world.tryGetConst<AiBlackboardRefComponent>(member);
    if (!ref || !aiGroupMember(world,ref->board,member)) return {};
    const auto* c=world.tryGetConst<AiGroupPlanComponent>(ref->board);
    if (!c || !currentAiGroup(c->plan,sim.tick()) ||
        !aiGroupMember(world,ref->board,Entity::fromPacked(c->plan.leader))) return {};
    for (const auto& row:c->plan.assignments)
        if (!aiGroupMember(world,ref->board,Entity::fromPacked(row.member))) return {};
    return c->plan;
}
template<class Authorize>
bool clearAiGroupPlan(Simulation& sim,Entity group,std::uint64_t revision,Authorize authorize) {
    auto& world=sim.world();
    const World& read=world;
    const auto* c=read.tryGetConst<AiGroupPlanComponent>(group);
    if (!c || !authorize(group,revision)) return false;
    auto staged=c->plan;
    if (!clearAiGroup(staged,revision,sim.tick())) return false;
    auto* out=world.tryGet<AiGroupPlanComponent>(group);
    if (!out) return false;
    out->plan=std::move(staged);
    return true;
}
} // namespace aiverse::lib
