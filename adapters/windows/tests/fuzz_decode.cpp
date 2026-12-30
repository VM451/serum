// Decoder fuzz harness: random buffers and mutated golden frames must never
// crash the frame decoder. Any frame that decodes must pass validate_frame.
#include "codec.hpp"

#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <random>
#include <sstream>
#include <vector>

using namespace serum;

static Bytes read_bytes(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + p.string());
    std::ostringstream ss;
    ss << in.rdbuf();
    std::string s = ss.str();
    return Bytes(s.begin(), s.end());
}

static uint32_t crc32(const Bytes& data) {
    uint32_t crc = 0xFFFFFFFFu;
    for (uint8_t b : data) {
        crc ^= b;
        for (int i = 0; i < 8; ++i) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

int main(int argc, char** argv) {
    std::string root = argc > 1 ? argv[1] : ".";
    uint64_t iterations = argc > 2 ? std::stoull(argv[2]) : 5000;
    std::filesystem::path golden_dir = std::filesystem::path(root) / "conformance" / "golden";
    std::vector<Bytes> goldens;
    for (const auto& entry : std::filesystem::directory_iterator(golden_dir)) {
        if (entry.path().extension() == ".bin") goldens.push_back(read_bytes(entry.path()));
    }
    if (goldens.empty()) {
        std::cerr << "fuzz: no golden frames in " << golden_dir << "\n";
        return 2;
    }
    std::mt19937_64 rng(0x5E12A5EEDu);
    uint64_t rejected = 0, accepted = 0, valid = 0;
    for (uint64_t i = 0; i < iterations; ++i) {
        Bytes input;
        int mode = static_cast<int>(rng() % 4);
        if (mode == 0) {
            input.resize(static_cast<size_t>(rng() % 257));
            for (auto& b : input) b = static_cast<uint8_t>(rng() & 0xFF);
        } else {
            const Bytes& base = goldens[static_cast<size_t>(rng() % goldens.size())];
            input = base;
            int mutations = 1 + static_cast<int>(rng() % 4);
            for (int m = 0; m < mutations; ++m) {
                int kind = static_cast<int>(rng() % 5);
                if (kind == 0 && !input.empty()) {
                    input[static_cast<size_t>(rng() % input.size())] ^= static_cast<uint8_t>(1u << (rng() % 8));
                } else if (kind == 1 && !input.empty()) {
                    input.resize(static_cast<size_t>(rng() % input.size()));
                } else if (kind == 2) {
                    input.push_back(static_cast<uint8_t>(rng() & 0xFF));
                } else if (kind == 3 && !input.empty()) {
                    input[static_cast<size_t>(rng() % input.size())] = static_cast<uint8_t>(rng() & 0xFF);
                } else if (input.size() > 12) {
                    input.resize(input.size() - 1);
                }
            }
        }
        try {
            Frame frame = decode_frame(input);
            ++accepted;
            validate_frame(frame);
            ++valid;
            (void)crc32(input);
        } catch (const DecodeError&) {
            ++rejected;
        } catch (const std::exception& e) {
            std::cerr << "fuzz: unexpected exception: " << e.what() << "\n";
            return 1;
        }
    }
    std::cout << "fuzz iterations=" << iterations << " rejected=" << rejected << " decoded=" << accepted
              << " validated=" << valid << " crashes=0\n";
    return 0;
}
