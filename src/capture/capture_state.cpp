#include "capture_state.h"

namespace ludoris::capture {

bool isTerminal(CaptureState s) {
    switch (s) {
        case CaptureState::Completed: case CaptureState::Canceled: case CaptureState::Discarded:
        case CaptureState::Failed: case CaptureState::Interrupted: return true;
        default: return false;
    }
}

bool isActive(CaptureState s) {
    switch (s) {
        case CaptureState::Preflight: case CaptureState::Armed: case CaptureState::Recording:
        case CaptureState::Stopping: case CaptureState::Finalizing: return true;
        default: return false;
    }
}

bool isLegalTransition(CaptureState from, CaptureState to) {
    using S = CaptureState;
    switch (from) {
        case S::Idle: return to == S::Preflight;
        case S::Preflight: return to == S::Armed || to == S::Canceled || to == S::Failed;
        case S::Armed: return to == S::Recording || to == S::Canceled || to == S::Failed || to == S::Interrupted;
        case S::Recording: return to == S::Stopping || to == S::Failed || to == S::Interrupted;
        case S::Stopping: return to == S::Finalizing || to == S::Discarded || to == S::Failed || to == S::Interrupted;
        case S::Finalizing: return to == S::Completed || to == S::Failed || to == S::Interrupted;
        // Terminal states only go back to Idle (see reset()).
        default: return false;
    }
}

CaptureState CaptureStateMachine::state() const {
    std::lock_guard lock(m_);
    return state_;
}

Status CaptureStateMachine::transition(CaptureState to) {
    std::lock_guard lock(m_);
    if (!isLegalTransition(state_, to))
        return makeError(ErrorCode::InvalidState, Subsystem::Capture, "That capture step is not allowed right now.",
                         std::string(toString(state_)) + " -> " + std::string(toString(to)));
    state_ = to;
    return Ok();
}

Status CaptureStateMachine::reset() {
    std::lock_guard lock(m_);
    if (!isTerminal(state_) && state_ != CaptureState::Idle)
        return makeError(ErrorCode::InvalidState, Subsystem::Capture, "A capture is still in progress.", std::string(toString(state_)));
    state_ = CaptureState::Idle;
    return Ok();
}

}  // namespace ludoris::capture
