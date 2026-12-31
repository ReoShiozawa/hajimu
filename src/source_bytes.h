#ifndef HAJIMU_SOURCE_BYTES_H
#define HAJIMU_SOURCE_BYTES_H
#include <stddef.h>
#include <stdbool.h>
// Native/WASM共通。長さを与えたホスト用APIは埋込NULと不正UTF-8を拒否する。
#define HAJIMU_HOST_SOURCE_MAX_BYTES (16u * 1024u * 1024u)
static inline bool valid_source_bytes(const unsigned char *s,size_t length) {
    if (!s || length > HAJIMU_HOST_SOURCE_MAX_BYTES) return false;
    for(size_t i=0;i<length;) {
        unsigned int first=s[i];
        if (first==0) return false;
        if (first<0x80) {i++;continue;}
        size_t count=first>=0xc2 && first<=0xdf?2:
                     first>=0xe0 && first<=0xef?3:
                     first>=0xf0 && first<=0xf4?4:0;
        if (!count || length-i<count) return false;
        for(size_t j=1;j<count;j++) if((s[i+j]&0xc0)!=0x80) return false;
        if ((first==0xe0&&s[i+1]<0xa0)||(first==0xed&&s[i+1]>=0xa0)||
            (first==0xf0&&s[i+1]<0x90)||(first==0xf4&&s[i+1]>=0x90)) return false;
        i+=count;
    }
    return true;
}
#endif
