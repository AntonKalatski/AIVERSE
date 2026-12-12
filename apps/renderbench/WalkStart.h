#pragma once
// Walk start override (--start, web ?start=): parsed apart from Bench.h so a unit test can reach it.
#include <algorithm>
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
}  // namespace aiverse::bench
