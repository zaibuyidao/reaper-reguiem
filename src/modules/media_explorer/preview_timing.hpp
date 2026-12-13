#pragma once
#include <cmath>

namespace audition {
struct Timing {
    double fraction{},seconds{},in{},out{1};

    // REAPER reports elapsed time / length of the selection. The overview
    // always maps angles to the entire file in the playback direction.
    void selection(double begin,double end,bool reversed){
        if(!(begin>=0 && begin<end && end<=1))return;
        in=reversed?1-end:begin;
        out=reversed?1-begin:end;
        fraction=in+fraction*(end-begin);
        seconds/=end-begin;
    }
};
}

namespace media::overview {
constexpr double turn=6.283185307179586;
// Time zero is at twelve o'clock. Positive screen Y points down.
inline double position(double x,double y){
    double t=std::atan2(x,-y)/turn;
    return t<0?t+1:t;
}
}
