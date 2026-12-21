#include "core/album_stream.h"
#include <cassert>
#include <cmath>

int main() {
    lib::audio::AlbumStream stream;
    FILE* file = tmpfile();
    assert(file);
    float samples[512]{};
    assert(stream.render(samples,256,1.f)==0);
    assert(stream.fill(file)==lib::audio::AlbumStream::Result::Error);
    rewind(file);
    for (int i=0;i<7003;++i) {
        fputc(i>>8,file); fputc(i&255,file);
        fputc(0x80,file); fputc(0,file);
    }
    rewind(file);
    int frame=0;
    for (int n=0;n<2000;++n) {
        while (stream.fill(file)==lib::audio::AlbumStream::Result::Filled) {}
        assert(stream.render(samples,256,0.5f)==256);
        for (int j=0;j<256;++j,++frame) {
            assert(samples[2*j]==(frame%7003)/65536.f);
            assert(samples[2*j+1]==-0.5f);
        }
    }
    fclose(file);
    puts("512000 frames, channel order, gain, looping and buffer wrap OK");
}
