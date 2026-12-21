#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>

namespace lib::audio {
// Single producer, single consumer. Only the worker touches the file.
// 128 KiB of interleaved 48 kHz stereo signed big-endian 16-bit samples.
class AlbumStream {
    static constexpr uint32_t capacity = 32768;
    unsigned char bytes_[capacity*4]{};
    std::atomic<uint32_t> read_{0}, write_{0};
public:
    enum class Result { Full, Filled, Error };
    Result fill(FILE* file) {
        const auto w = write_.load(std::memory_order_relaxed);
        const auto free = capacity - (w-read_.load(std::memory_order_acquire));
        if (free < 2048) return Result::Full;
        const auto at = w % capacity;
        const auto amount = std::min<uint32_t>(2048,capacity-at);
        size_t n = fread(bytes_+4*at,4,amount,file);
        if (!n && feof(file) && fseek(file,0,SEEK_SET)==0)
            n = fread(bytes_+4*at,4,amount,file);
        if (!n) return Result::Error;
        write_.store(w+uint32_t(n),std::memory_order_release);
        return Result::Filled;
    }
    uint32_t render(float* out, uint32_t frames, float gain) {
        const auto r = read_.load(std::memory_order_relaxed);
        const auto n = std::min(frames,write_.load(std::memory_order_acquire)-r);
        for (uint32_t i=0;i<n;++i) {
            const auto* p = bytes_+4*((r+i)%capacity);
            for (int ch=0;ch<2;++ch,p+=2) {
                const int sample = (int(p[0])<<8) | p[1];
                out[i*2+ch] = (sample >= 32768 ? sample-65536 : sample)*(gain/32768.f);
            }
        }
        read_.store(r+n,std::memory_order_release);
        return n;
    }
};
}
