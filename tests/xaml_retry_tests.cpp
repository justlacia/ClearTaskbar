#include "xaml_retry.hpp"
using namespace cleartaskbar;

int main() {
    // Explorer accepted endpoint 1 but its TaskbarFrame was not yet published.
    // First try the other endpoints in the current pass.
    if (XamlRetryAction(true, true, 0) != RetryAction::nextCandidate) return 1;
    // No other endpoint accepted the connection. Reopen all candidates, including 1.
    if (XamlRetryAction(true, false, 0) != RetryAction::newPass) return 2;
    if (XamlRetryAction(false, true, 1) != RetryAction::stop) return 3;
    if (XamlRetryAction(true, false, 2) != RetryAction::newPass) return 4;
    if (XamlRetryAction(true, false, 3) != RetryAction::stop) return 5;
    return 0;
}
