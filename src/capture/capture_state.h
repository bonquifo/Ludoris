#pragma once
// B3.8: the capture state machine's transition table. Every transition not listed is rejected.
#include "../domain/dto/capture.h"
#include "../domain/result.h"

#include <mutex>

namespace ludoris::capture {

// Idle -> Preflight -> Armed -> Recording -> Stopping -> Finalizing -> Completed, plus the terminal states Canceled,
// Discarded, Failed and Interrupted, each reachable only from the stages where it makes sense.
bool isLegalTransition(CaptureState from, CaptureState to);
bool isTerminal(CaptureState s);
bool isActive(CaptureState s);   // a capture occupies the machine (Preflight..Finalizing)

class CaptureStateMachine {
public:
    CaptureState state() const;
    // Applies a transition atomically; InvalidState when it is illegal (the state is unchanged).
    Status transition(CaptureState to);
    // Terminal -> Idle so the same service can run another capture.
    Status reset();

private:
    mutable std::mutex m_;
    CaptureState state_ = CaptureState::Idle;
};

}  // namespace ludoris::capture
