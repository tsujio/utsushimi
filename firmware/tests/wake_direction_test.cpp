#include "audio/wake_direction.h"
#include "audio/pcm_decimator.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
using namespace utsushimi;
int main() {
    AudioSampleClock clock;
    auto p=clock.take(240); assert(p.first==0 && p.epoch==0);
    p=clock.take(37); assert(p.first==240);
    p=clock.gap(); assert(p.first==0 && p.epoch==1);
    assert(clock.take(240).first==0);
    // Exactly map each produced recognition frame back to the FIR centre.
    int16_t pcm[512]{};
    WakePcmInput stream(pcm,512);
    uint64_t end=0; unsigned frames=0;
    for(uint64_t i=0;i<4000;++i) if(stream.add_at(10000,240+i,end)) {
        assert(end==1839+1536*frames); ++frames;
    }
    assert(frames==2);
    stream.reset(); frames=0;
    for(uint64_t i=0;i<1700;++i) if(stream.add_at(-10000,9000+i,end)) {
        assert(end==10599); ++frames;
    }
    assert(frames==1);
    WakeDirectionMatcher matcher;
    matcher.set_epoch(0);
    uint32_t sequence=0;
    auto add=[&](uint64_t end_sample,float lag,bool valid=true,uint32_t epoch=0) {
        DirectionWindow w;
        w.position={epoch,end_sample-kDirectionWindow}; w.sequence=++sequence;
        DirectionResult r; r.valid=valid; r.reason=valid?"ok":"weak_peak";
        r.lag_samples=lag; r.normalized_peak=0.8f; r.peak_ratio=2;
        matcher.add(w,r);
    };
    WakeDirectionSelection out, old;
    WakeDirectionRequest request{1,0,48000,0,1000000};
    assert(!matcher.begin(request,old));
    assert(!matcher.poll(1199999,out));
    assert(matcher.poll(1200000,out) && !out.valid && !std::strcmp(out.reason,"no_history"));
    assert(!matcher.poll(1300000,out)); // exactly once
    for(int i=0;i<5;++i) add(38000+2048*i,-6.0f+0.1f*(i%2));
    // Exclude high-score future audio belonging to a subsequent utterance.
    add(50000,9); add(52048,9); add(54096,9);
    assert(!matcher.begin(request,old));
    assert(matcher.poll(1200000,out) && out.valid && out.angle_deg<0 && out.support>=3);
    assert(out.support_end<=48000 && out.support_first>=9600);
    assert(std::abs(out.lag_samples+6)<0.11f);
    // Nothing after completion can revise the returned wake direction.
    add(57000,11); assert(!matcher.poll(1210000,out));
    matcher.set_epoch(1); sequence=0; request={2,1,50000,0,2000000};
    for(int i=0;i<3;++i) add(40000+2048*i,0,true,1);
    matcher.begin(request,old);
    assert(matcher.poll(2200000,out) && out.valid && std::abs(out.angle_deg)<0.01f);
    // Input gaps immediately invalidate pending requests and stale in-flight work.
    matcher.begin(request,old); matcher.set_epoch(2); add(48000,8,true,1);
    assert(matcher.poll(2100000,out) && !out.valid && out.discard && !std::strcmp(out.reason,"epoch_mismatch"));
    request={3,2,50000,0,3000000}; matcher.begin(request,old);
    assert(matcher.poll(3200000,out) && !out.valid);
    // Missing queue windows and invalid windows may be bridged with support.
    for(int i=0;i<5;++i) { if(i==1) ++sequence; add(38000+i*2048,8,i!=2,2); }
    matcher.begin(request,old);
    assert(matcher.poll(3200000,out) && out.valid && out.angle_deg>0 && out.missing==1);
    // Latest unsupported direction does not replace an earlier supported group.
    add(49000,-9,true,2); matcher.begin(request,old);
    assert(matcher.poll(3200000,out) && out.valid && out.angle_deg>0);
    // Conflicting groups in one 250ms interval must be unknown.
    matcher.set_epoch(3); sequence=0; request={4,3,60000,0,4000000};
    for(int i=0;i<6;++i) add(48000+2048*i,i%2?8:-8,true,3);
    matcher.begin(request,old);
    assert(matcher.poll(4200000,out) && !out.valid && !std::strcmp(out.reason,"competing_directions"));
    // A clean restart of WakeNet cannot use pre-restart direction history.
    request.clean_start=57000; matcher.begin(request,old);
    assert(matcher.poll(4200000,out) && !out.valid);
    // A late worker can still add past audio before the 200ms deadline.
    matcher.set_epoch(4); sequence=0; request={5,4,50000,0,5000000}; matcher.begin(request,old);
    assert(!matcher.poll(5100000,out));
    for(int i=0;i<3;++i) add(40000+2048*i,5,true,4);
    assert(matcher.poll(5200000,out) && out.valid);
    // Replacement emits one unknown for the previous request.
    matcher.begin(request,old); auto newer=request; newer.id=6;
    assert(matcher.begin(newer,old) && old.discard && old.request.id==5 && !std::strcmp(old.reason,"superseded"));
    assert(matcher.poll(5200000,out) && out.request.id==6);
    matcher.begin(newer,old);
    assert(matcher.poll(5600001,out) && !out.valid && !std::strcmp(out.reason,"stale_request"));
    matcher.begin(newer,old);
    assert(matcher.poll(4999999,out) && !out.valid);
    // Ring overwrite is bounded, and cannot manufacture history for an old call.
    matcher.set_epoch(5); sequence=0;
    for(int i=0;i<120;++i) add(2000+2048*i,-4,true,5);
    request={7,5,10000,0,6000000}; matcher.begin(request,old);
    assert(matcher.poll(6200000,out) && !out.valid);
    request={8,5,60000,0,6000000}; matcher.begin(request,old);
    assert(matcher.poll(6200000,out) && !out.valid && !std::strcmp(out.reason,"history_overwritten"));
    request={9,5,247000,0,6000000}; matcher.begin(request,old);
    assert(matcher.poll(6200000,out) && out.valid);
    request.clean_start=request.sample_end+1; matcher.begin(request,old);
    assert(matcher.poll(6200000,out) && !out.valid && !std::strcmp(out.reason,"bad_audio_position"));
    std::printf("Wake direction matching and PCM positions passed; history_bytes=%zu\n",sizeof(matcher));
}
