#pragma once
// Walk start override (--start, web ?start=): parsed apart from Bench.h so a unit test can reach it.
#include <algorithm>
#include <cctype>
#include <utility>
#include <cmath>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <vector>

namespace aiverse::bench {
// "x,y,z[,yawDegrees[,pitchDegrees]]" (--start, web ?start=): 3 to 5 finite numbers.
inline std::vector<double> parseWalkStart(const std::string& text) {
    std::vector<double> v;size_t at=0;
    while(at<=text.size()){
        const size_t comma=std::min(text.find(',',at),text.size());
        const std::string part=text.substr(at,comma-at);
        char* end=nullptr;const double x=std::strtod(part.c_str(),&end);
        if(part.empty()||end!=part.c_str()+part.size()||!std::isfinite(x))
            throw std::runtime_error("--start: expected x,y,z[,yaw[,pitch]] in metres / degrees, got '"+text+"'");
        v.push_back(x);at=comma+1;
    }
    if(v.size()<3||v.size()>5)throw std::runtime_error("--start: expected 3 to 5 numbers (x,y,z[,yaw[,pitch]]), got '"+text+"'");
    return v;
}
// Named regression pose (recipe walk.poses {"name": [x,y,z,yaw,pitch]}; --start name, web ?start=name):
// a letter or '_' first, then letters, digits, '_' or '-'. Numbers are never names.
inline bool isWalkPoseName(const std::string& text) {
    if(text.empty()||!(std::isalpha(static_cast<unsigned char>(text[0]))||text[0]=='_'))return false;
    for(char c:text)if(!(std::isalnum(static_cast<unsigned char>(c))||c=='_'||c=='-'))return false;
    return true;
}
using WalkPoses=std::vector<std::pair<std::string,std::vector<double>>>;
// --start value -> x,y,z[,yaw[,pitch]]: a pose name from walk.poses or the numbers themselves.
inline std::vector<double> resolveWalkStart(const std::string& text, const WalkPoses& poses) {
    if(!isWalkPoseName(text))return parseWalkStart(text);
    std::string names;
    for(const auto& [name,values]:poses){
        if(name==text){
            if(values.size()<3||values.size()>5)throw std::runtime_error("walk.poses."+name+": expected [x,y,z,yaw?,pitch?]");
            for(double x:values)if(!std::isfinite(x))throw std::runtime_error("walk.poses."+name+": numbers must be finite");
            return values;
        }
        names+=(names.empty()?"":", ")+name;
    }
    throw std::runtime_error("--start: no pose '"+text+"' in walk.poses"+(names.empty()?std::string(" (the recipe has none)"):" (have: "+names+")"));
}
}  // namespace aiverse::bench
