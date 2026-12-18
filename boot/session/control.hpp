// SPDX-License-Identifier: MIT
#pragma once
#include "frames.hpp"

namespace uke::session::control {
// Anonymous socketpair only. Neither endpoint accepts component names,
// shell commands, storage handles or credentials from the other side.
enum class Action : uint32_t {
    windows = 1, outputs, open, offer, bound, closeRequest, finished, retired, start,
    mappedOutputs, primaryOffer, secondaryOffer
};
struct Command {
    uint32_t magic = 0x31434b55; // UKC1
    Action action{};
    uint64_t view = 0;
    uint32_t request = 0;
    uint32_t task = 0;

    bool descriptor() const {
        return action == Action::offer || action == Action::primaryOffer ||
               action == Action::secondaryOffer;
    }
    bool valid() const {
        if (magic != 0x31434b55 || view > INT64_MAX || request > INT32_MAX || task > INT32_MAX)
            return false;
        switch (action) {
        case Action::primaryOffer:
        case Action::secondaryOffer: return view && !task && !request;
        case Action::windows:
        case Action::mappedOutputs:
        case Action::outputs: return !view && !request && !task;
        case Action::open: return !view && request && !task;
        case Action::bound: return view && (request ? task != 0 : task == 0);
        case Action::offer:
        case Action::start:
        case Action::closeRequest:
        case Action::finished:
        case Action::retired: return view && !task;
        }
        return false;
    }
};
static_assert(sizeof(Command) == 24);
inline Command message(Action action, uint64_t view = 0, uint32_t request = 0, uint32_t task = 0) {
    Command result;
    result.action = action;
    result.view = view;
    result.request = request;
    result.task = task;
    return result;
}
} // namespace uke::session::control
