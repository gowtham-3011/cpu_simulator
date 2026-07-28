#include <iostream>
#include <string>
#include <vector>

#include "simulator.h"

namespace {

void printUsage(const char* prog) {
    std::cout <<
        "Usage: " << prog << " <program_file> [options]\n\n"
        "Cache options:\n"
        "  --cache-size <bytes>     total cache size in bytes (default 256)\n"
        "  --assoc <n>              set associativity (default 2)\n"
        "  --block-size <bytes>     cache block size in bytes (default 16)\n"
        "  --hit-latency <cycles>   cycles for a cache hit (default 1)\n"
        "  --miss-penalty <cycles>  cycles for a cache miss (default 20)\n"
        "  --no-cache               disable the cache (perfect 1-cycle memory)\n\n"
        "Hazard-handling options:\n"
        "  --no-forward             disable EX-stage forwarding (stall-only pipeline)\n"
        "  --no-hazard-detection    disable all data-hazard handling (naive baseline --\n"
        "                           produces WRONG results on purpose, for comparison)\n\n"
        "Output options:\n"
        "  --quiet                  suppress the cycle-by-cycle diagram\n"
        "  --no-verify              skip the single-cycle reference correctness check\n"
        "  --max-cycles <n>         safety cutoff on simulated cycles (default 200000)\n"
        "  -h, --help               show this message\n";
}

bool parseIntArg(const std::string& s, int& out) {
    try {
        size_t consumed = 0;
        out = std::stoi(s, &consumed);
        return consumed == s.size();
    } catch (...) {
        return false;
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        printUsage(argv[0]);
        return 1;
    }

    sim::SimOptions opts;
    std::vector<std::string> args(argv + 1, argv + argc);

    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];

        auto needValue = [&](int& dest) -> bool {
            if (i + 1 >= args.size() || !parseIntArg(args[i + 1], dest)) {
                std::cerr << "Error: " << a << " requires an integer argument\n";
                return false;
            }
            ++i;
            return true;
        };

        if (a == "-h" || a == "--help") {
            printUsage(argv[0]);
            return 0;
        } else if (a == "--cache-size") {
            if (!needValue(opts.cache.sizeBytes)) return 1;
        } else if (a == "--assoc") {
            if (!needValue(opts.cache.assoc)) return 1;
        } else if (a == "--block-size") {
            if (!needValue(opts.cache.blockSize)) return 1;
        } else if (a == "--hit-latency") {
            if (!needValue(opts.cache.hitLatency)) return 1;
        } else if (a == "--miss-penalty") {
            if (!needValue(opts.cache.missPenalty)) return 1;
        } else if (a == "--no-cache") {
            opts.cache.enabled = false;
        } else if (a == "--no-forward") {
            opts.pipeline.forwardingEnabled = false;
        } else if (a == "--no-hazard-detection") {
            // The naive baseline disables forwarding too, so that every RAW
            // hazard -- not just load-use -- is left completely unhandled.
            // That's what makes the resulting wrong answers demonstrate the
            // *need* for hazard handling, not just an incomplete case of it.
            opts.pipeline.hazardDetectionEnabled = false;
            opts.pipeline.forwardingEnabled = false;
        } else if (a == "--quiet") {
            opts.quiet = true;
        } else if (a == "--no-verify") {
            opts.noVerify = true;
        } else if (a == "--max-cycles") {
            int v = 0;
            if (!needValue(v)) return 1;
            opts.pipeline.maxCycles = v;
        } else if (!a.empty() && a[0] == '-') {
            std::cerr << "Unknown option: " << a << "\n";
            printUsage(argv[0]);
            return 1;
        } else if (opts.programPath.empty()) {
            opts.programPath = a;
        } else {
            std::cerr << "Unexpected argument: " << a << "\n";
            return 1;
        }
    }

    if (opts.programPath.empty()) {
        std::cerr << "Error: no program file given\n";
        printUsage(argv[0]);
        return 1;
    }

    return sim::runSimulator(opts);
}
