#pragma once
#include "engine/core/Fixed.h"
#include "engine/data/Json.h"
#include <algorithm>
#include <map>
#include <set>
#include <vector>
#include <stdexcept>
#include <cstdint>

namespace aiverse::strategic {
// Owner-side economic obligations. No replacement treasury or diplomacy
// state: the caller passes the existing treasury snapshot and signed terms.
struct TreatyPayment {
    int64_t giver{};
    std::string resource;
    int64_t amount{},perRound{};
};
using TreatyWallet=std::vector<std::vector<Real>>;
struct TreatyContract {
    int64_t from{},to{};
    uint32_t remaining{}; // ordinary installments still due; zero for tribute
    bool tribute{};
    std::vector<TreatyPayment> items;
};
struct TreatyPaymentReceipt {
    int64_t from{},to{};
    bool tribute{},paid{};
    uint32_t remaining{};
};
inline bool treatyPaymentsValid(const std::vector<TreatyPayment>& items,int64_t a,int64_t b){
    if(items.empty()||items.size()>32||a<=0||b<=0||a==b)return false;
    std::set<std::pair<int64_t,std::string>> seen;
    for(const auto& item:items)
        if((item.giver!=a&&item.giver!=b)||item.resource.empty()||item.resource.size()>64||
           item.amount<0||item.amount>1000000||item.perRound<0||item.perRound>1000000||
           (!item.amount&&!item.perRound)||!seen.emplace(item.giver,item.resource).second)return false;
    return true;
}
inline bool treatyResourcesValid(const std::vector<TreatyPayment>& items,const std::vector<std::string>& resources){
    return std::all_of(items.begin(),items.end(),[&](const auto& item){
        return std::find(resources.begin(),resources.end(),item.resource)!=resources.end();
    });
}
// Check all gross debits against the opening wallet. Incoming transfers cannot
// finance outgoing commitments in the same deal. Commit all terms or none.
inline bool settleTreatyPayments(TreatyWallet& money,const std::vector<std::string>& resources,
    int64_t a,int64_t b,const std::vector<TreatyPayment>& items,bool signing){
    if(!treatyPaymentsValid(items,a,b)||!treatyResourcesValid(items,resources)||
       size_t(a)>=money.size()||size_t(b)>=money.size()||
       money[size_t(a)].size()!=resources.size()||money[size_t(b)].size()!=resources.size())return false;
    using Key=std::pair<int64_t,size_t>;
    std::map<Key,int64_t> debit,credit;
    for(const auto& item:items){
        const auto n=q16(Real::fromInt(item.perRound+(signing?item.amount:0)));
        const auto idx=size_t(std::find(resources.begin(),resources.end(),item.resource)-resources.begin());
        debit[{item.giver,idx}]+=n;credit[{item.giver==a?b:a,idx}]+=n;
    }
    for(const auto& [key,value]:debit)
        if(q16(money[size_t(key.first)][key.second])<value)return false;
    auto next=money;
    for(const auto& [key,value]:debit){auto& stock=next[size_t(key.first)][key.second];stock=fromQ16(q16(stock)-value);}
    for(const auto& [key,value]:credit){
        auto& stock=next[size_t(key.first)][key.second];
        if(q16(stock)>INT64_MAX-value)return false;
        stock=fromQ16(q16(stock)+value);
    }
    money=std::move(next);return true;
}
} // namespace aiverse::strategic
