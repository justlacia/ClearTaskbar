#pragma once

namespace cleartaskbar {
enum class RetryAction { stop, nextCandidate, newPass };

constexpr RetryAction XamlRetryAction(bool retryable, bool moreCandidates, unsigned completedRetries) {
    if (!retryable) return RetryAction::stop;
    if (moreCandidates) return RetryAction::nextCandidate;
    return completedRetries < 3 ? RetryAction::newPass : RetryAction::stop;
}
}
