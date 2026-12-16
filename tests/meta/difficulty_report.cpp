// Emit an aggregate report from synthetic terminal outcomes on a saved test project.
#include "engine/meta/DifficultyExperiment.h"
#include <ctime>
#include <iostream>

int main(int argc, char** argv) {
    if (argc != 2) return 1;
    const auto manifest = aiverse::Json::parseFile(argv[1]);
    aiverse::meta::DifficultyWindow window(manifest);
    for (int i=0; i<400; ++i) {
        const auto key = "synthetic-" + std::to_string(i);
        for (int level=1; level<=4; ++level) {
            if (!window.record(key,false,level,1,i%10<level)) return 2;
            if (window.record(key,false,level,2,false)) return 3;
        }
    }
    std::cout << window.snapshot(std::time(nullptr)).dump(-1) << '\n';
}
