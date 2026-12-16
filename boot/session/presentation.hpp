// SPDX-License-Identifier: MIT
#pragma once
#include "frame-channel.hpp"

namespace uke::session {

// GUI-thread owner for all frame sockets. Install a separate instance per
// unlocked user session. Callbacks cannot modify the current view tree.
class Presentation final {
    using Offer = std::function<bool(const View&, int)>;
    using Notice = std::function<void(Change, const View&)>;
    using Lost = std::function<void(ViewId)>;
    using Input = std::function<void(const View&, const Pointer&)>;
    Offer offer;
    Notice notice;
    Lost lost;
    Input input;
    bool waitForOwner;
    std::map<ViewId, std::unique_ptr<FrameChannel>> channels;
    std::set<ViewId> failed;
    Views views;

    void disconnect(ViewId id) {
        if (failed.insert(id).second) lost(id);
    }

    void change(Change event, const View& view) {
        if (event == Change::retire) {
            channels.erase(view.id);
            failed.erase(view.id);
        } else if (event == Change::configure && !failed.contains(view.id)) {
            auto it = channels.find(view.id);
            if (it != channels.end()) {
                if (!it->second->configure(view)) disconnect(view.id);
            } else {
                open(view);
            }
        }
        notice(event, view);
    }

    void open(const View& view) {
        int pair[2];
        if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0, pair) != 0)
            return disconnect(view.id);
        frames::Fd host(pair[0]), guest(pair[1]);
        // Offer a borrowed descriptor only to the supervisor. It must pass
        // or duplicate it synchronously and bind it to this exact view.
        if (!offer(view, guest.value)) return disconnect(view.id);
        try {
            auto channel = std::make_unique<FrameChannel>(std::move(host), views, view,
                [this](ViewId id) { disconnect(id); }, waitForOwner);
            channels.emplace(view.id, std::move(channel));
        } catch (const std::invalid_argument&) {
            disconnect(view.id);
        }
    }

public:
    Presentation(Offer present, Notice changes, Lost disconnected, Input pointer = {},
                 bool requireBinding = false)
        : offer(std::move(present)), notice(std::move(changes)),
          lost(std::move(disconnected)), input(std::move(pointer)), waitForOwner(requireBinding),
          views([this](Change c, const View& v) { change(c, v); },
                [this](const View& v, const Pointer& p) {
                    if (input && channels.contains(v.id) && !failed.contains(v.id) &&
                        channels.at(v.id)->active()) input(v, p);
                }) {
        if (!offer || !notice || !lost) throw std::invalid_argument("missing display supervisor");
    }
    ~Presentation() { clear(); }
    bool activate(ViewId id) {
        if (!channels.contains(id) || failed.contains(id)) return false;
        channels.at(id)->activate();
        return channels.at(id)->active();
    }
    uint64_t lastAccepted(ViewId id) const {
        auto it = channels.find(id);
        return it == channels.end() ? 0 : it->second->lastAccepted();
    }
    void sendContacts(const View& view, const Pointer& sample) {
        auto it = channels.find(view.id);
        if (it != channels.end()) it->second->contactsFor(view, sample);
    }
    void showDisplays() { views.showDisplays(); }
    ViewId showTask(TaskId task, const QString& label, QSize size) {
        return views.showTask(task, label, size);
    }
    void removeTask(TaskId task) { views.removeTask(task); }
    void clear() { views.clear(); }
};
} // namespace uke::session
