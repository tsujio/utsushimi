#include "audio/sound_direction.h"
#include "audio/direction_summary.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <complex>
#include <cstdio>
#include <random>
#include <vector>
using namespace utsushimi;
// Portable radix-2 oracle with the same unnormalised FFT / 1/N IFFT contract.
void fft(void *, float *data, bool inverse) {
    constexpr int n = kDirectionFft;
    std::vector<std::complex<double>> x(n);
    for (int i=0;i<n;++i) x[i]={data[2*i],data[2*i+1]};
    for (int i=1,j=0;i<n;++i) {
        int bit=n/2; for (;j&bit;bit>>=1) j^=bit; j^=bit;
        if (i<j) std::swap(x[i],x[j]);
    }
    for (int len=2;len<=n;len*=2) {
        auto wlen=std::polar(1.0,(inverse?2:-2)*3.141592653589793/len);
        for (int i=0;i<n;i+=len) {
            std::complex<double> w=1;
            for (int j=0;j<len/2;++j) {
                auto a=x[i+j],b=x[i+j+len/2]*w;
                x[i+j]=a+b; x[i+j+len/2]=a-b; w*=wlen;
            }
        }
    }
    for(int i=0;i<n;++i) { data[2*i]=x[i].real()/(inverse?n:1); data[2*i+1]=x[i].imag()/(inverse?n:1); }
}
int32_t word(double v) { return int32_t(std::clamp(v,-0.99,0.99)*8388608)*256; }
int main() {
    SoundDirection estimator;
    DirectionWindow w;
    std::mt19937 rng(173);
    std::uniform_real_distribution<double> noise(-0.1,0.1);
    std::vector<double> signal(1400);
    for(auto &s:signal) s=noise(rng);
    auto fill=[&](int delay,double amplitude=1) {
        for(size_t i=0;i<kDirectionWindow;++i) {
            w.pcm[2*i]=word(amplitude*signal[i+100]);
            w.pcm[2*i+1]=word(amplitude*signal[i+100-delay]);
        }
    };
    auto estimate=[&] { return estimator.estimate(w,fft,nullptr); };
    for(int delay=-13;delay<=13;++delay) {
        fill(delay); auto r=estimate();
        assert(r.valid && std::abs(r.lag_samples+delay)<0.1);
        assert(delay==0 || r.angle_deg*delay<0);
    }
    w={}; assert(!estimate().valid);
    fill(5,0.001); assert(!estimate().valid);
    // Dominant peak outside physical interval cannot be accepted as a sidelobe.
    for(int delay: {15,-15,30,-30}) { fill(delay); assert(!estimate().valid); }
    // Uncorrelated broadband noise.
    fill(0); for(size_t i=0;i<kDirectionWindow;++i) w.pcm[2*i+1]=word(noise(rng));
    assert(!estimate().valid);
    // Two equal paths produce competing peaks.
    fill(0); for(size_t i=0;i<kDirectionWindow;++i) w.pcm[2*i+1]=word(signal[i+95]+signal[i+105]);
    assert(!estimate().valid);
    // Speech-like band-limited harmonic mixture with fractional delays.
    for(double delay: {-6.3,4.25}) {
        std::vector<double> phases(120); for(auto &p:phases) p=noise(rng)*30;
        auto speech=[&](double t) { double sum=0; for(int k=0;k<120;++k) sum+=0.004*std::cos(2*3.141592653589793*(200+70*k)*t/48000+phases[k]); return sum; };
        for(size_t i=0;i<kDirectionWindow;++i) { w.pcm[2*i]=word(speech(i)); w.pcm[2*i+1]=word(speech(i-delay)); }
        auto r=estimate();
        std::fprintf(stderr,"fractional delay %.2f -> lag %.3f peak %.3f ratio %.2f valid %d\n",delay,r.lag_samples,r.peak,r.peak_ratio,r.valid);
        assert(r.valid && std::abs(r.lag_samples+delay)<0.4);
    }
    // Voice bandwidth must not fail merely because high-frequency bins are empty.
    for (int trial=0; trial<12; ++trial) {
        const double delay = (trial%3-1)*8.25;
        std::vector<double> phases(100);
        for (auto &p:phases) p=noise(rng)*30;
        auto voice=[&](double t) {
            double sum=0;
            for (int k=0;k<100;++k) sum+=0.003*std::cos(2*3.141592653589793*(300+27*k)*t/48000+phases[k]);
            return sum;
        };
        for(size_t i=0;i<kDirectionWindow;++i) {
            w.pcm[2*i]=word(voice(i)); w.pcm[2*i+1]=word(voice(i-delay));
        }
        auto r=estimate();
        std::fprintf(stderr,"voice lag %.2f => %.3f norm %.3f band %.0f ratio %.2f %s\n",-delay,r.lag_samples,r.normalized_peak,r.bandwidth_hz,r.peak_ratio,r.reason);
        assert(r.valid && std::abs(r.lag_samples+delay)<0.5);
    }
    // Voice-band independent signals, unresolved paths, and impossible delays.
    for (int trial=0;trial<9;++trial) {
        std::vector<double> phase_a(100), phase_b(100);
        for(auto &p:phase_a) p=noise(rng)*30;
        for(auto &p:phase_b) p=noise(rng)*30;
        auto voice=[&](double t, const std::vector<double> &phases) {
            double sum=0;
            for(int k=0;k<100;++k) sum+=0.003*std::cos(2*3.141592653589793*(300+27*k)*t/48000+phases[k]);
            return sum;
        };
        for(size_t i=0;i<kDirectionWindow;++i) {
            const double t=i;
            w.pcm[2*i]=word(voice(t,phase_a));
            const double right=trial%3==0 ? voice(t,phase_b) : trial%3==1 ?
                0.5*(voice(t-10,phase_a)+voice(t+10,phase_a)) : voice(t-24,phase_a);
            w.pcm[2*i+1]=word(right);
        }
        auto r=estimate();
        assert(!r.valid);
    }
    // Multiple independent noise realizations and levels remain invalid.
    for(int trial=0;trial<40;++trial) {
        for(size_t i=0;i<kDirectionWindow;++i) {
            w.pcm[2*i]=word(noise(rng)); w.pcm[2*i+1]=word(noise(rng));
        }
        assert(!estimate().valid);
    }
    // Narrow-band periodic signal has ambiguous direction.
    for(size_t i=0;i<kDirectionWindow;++i) {
        w.pcm[2*i]=word(0.1*std::sin(2*3.141592653589793*i/48));
        w.pcm[2*i+1]=word(0.1*std::sin(2*3.141592653589793*(double(i)-6)/48));
    }
    assert(!estimate().valid);
    // Edge impulses do not wrap into the physical interval.
    w={}; w.pcm[2*16]=word(0.5); w.pcm[2*(kDirectionWindow-17)+1]=word(0.5);
    assert(!estimate().valid);
    w={}; w.pcm[2*16]=word(0.5); w.pcm[2*23+1]=word(0.5);
    { auto r=estimate(); assert(r.valid && std::abs(r.lag_samples+7)<0.1); }
    // Exact non-overlapping collection, partial reads, gap resets and timestamps.
    DirectionCollector collector;
    std::vector<int32_t> pcm(240*2); int published=0;
    for(int block=0;block<18;++block) {
        for(int i=0;i<240;++i) pcm[2*i]=pcm[2*i+1]=block*240+i;
        collector.add(pcm.data(),240,(block+1)*5000,{0,uint64_t(block)*240},[&](const DirectionWindow &v) {
            assert(v.sequence==uint32_t(published+1));
            assert(v.position.epoch==0 && v.position.first==published*kDirectionHop);
            assert(v.pcm[0]==int(published*kDirectionHop));
            assert(v.pcm[2046]==int(published*kDirectionHop+1023));
            assert(std::abs(v.end_us-int64_t(published*kDirectionHop+kDirectionWindow)*1000000LL/48000)<=1);
            ++published;
        });
    }
    assert(published==2); collector.reset();
    // Reset also cancels hop skipping and discards pre-gap partial samples.
    int after_gap=0;
    for(int block=0;block<5;++block)
        collector.add(pcm.data(),240,50000+block*5000,{1,uint64_t(block)*240},[&](const DirectionWindow &v) {
            assert(v.sequence==3 && v.position.epoch==1 && v.position.first==0); ++after_gap;
        });
    assert(after_gap==1);
    collector.reset();
    collector.add(pcm.data(),240,50000,{2,0},[&](const DirectionWindow &) { assert(false); });
    // Even without an explicit reset, a shared epoch change cannot join windows.
    collector.reset();
    std::vector<int32_t> half(512*2,123);
    collector.add(half.data(),512,100000,{3,0},[&](const DirectionWindow &) { assert(false); });
    collector.add(half.data(),512,110000,{4,0},[&](const DirectionWindow &) { assert(false); });
    unsigned epoch_windows=0;
    collector.add(half.data(),512,120000,{4,512},[&](const DirectionWindow &v) {
        assert(v.position.epoch==4 && v.position.first==0); ++epoch_windows;
    });
    assert(epoch_windows==1);
    // A brief valid window survives later invalid windows within a report.
    DirectionSummary summary;
    DirectionResult invalid, valid;
    valid.valid=true; valid.reason="ok"; valid.normalized_peak=0.8f; valid.angle_deg=-35;
    summary.add(invalid,100,20); summary.add(valid,200,90); summary.add(invalid,300,30);
    assert(summary.analyzed==3 && summary.valid==1 && summary.low_energy==2);
    assert(summary.representative.valid && summary.representative.angle_deg==-35);
    assert(summary.result_end_us==200 && summary.first_us==100 && summary.last_us==300 && summary.compute_max_us==90);
    summary={}; assert(!summary.analyzed && !summary.representative.valid);
    std::puts("sound direction tests passed");
}
