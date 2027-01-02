#ifndef XYF_WORK_HPP
#define XYF_WORK_HPP

namespace xyf_core {
// Optional checkpoints let the current owner service transport and cancel work.
// The callback must not reenter the operation or modify its input or workspace.
// A false answer is terminal for this Work instance.
class Work {
public:
    Work(void* context, bool (*keep_going)(void*)) : context_(context), keep_going_(keep_going), cancelled_(false) {}
    __attribute__((always_inline)) bool checkpoint() {
        if (!cancelled_ && keep_going_) cancelled_ = !keep_going_(context_);
        return !cancelled_;
    }
    bool cancelled() const { return cancelled_; }

private:
    void* context_;
    bool (*keep_going_)(void*);
    bool cancelled_;
};
// The callback's call is in native/work.cpp, its load right beside it for the Blackfin call audit.
namespace work_detail {
bool call(Work& work);
}
static inline bool checkpoint(Work* work) { return !work || work_detail::call(*work); }
inline bool cancelled(const Work* work) { return work && work->cancelled(); }
}

#endif
